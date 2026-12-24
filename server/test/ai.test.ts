import assert from "node:assert/strict";
import { afterEach, test } from "node:test";
import { AIUnavailableError, getFix } from "../src/ai/index.ts";
import { parseFix, parseHint } from "../src/ai/parse.ts";
import { buildFixQuestion, buildHintQuestion } from "../src/ai/prompts.ts";
import type { Frame, FixRequest } from "../src/types.ts";

const frame: Frame = { function: "main", file: "null_deref_buggy.c", line: 1, locals: { p: "0x0 (NULL)" } };

const req: FixRequest = {
  language: "c",
  source: "int main(void) { int *p = 0; *p = 42; }",
  crash_report: {
    signal: "SIGSEGV",
    raw_signal: 11,
    description: "Segmentation fault",
    debugger: "gdb",
    crash_frame: frame,
    frames: [frame],
    warnings: [],
  },
  compiler_output: "",
  mode: "fix",
  platform: "linux",
  client_version: "0.1.0",
};

const good = {
  explanation: "p is NULL, so writing to it crashes.",
  fix: "Point p at a real int.",
  corrected_code: "int main(void) { int x; int *p = &x; *p = 42; }",
};
const env = { GEMINI_API_KEY: "test-key" };

// No test calls the real AI: fetch is replaced by a list of prepared replies.
const realFetch = globalThis.fetch;
afterEach(() => {
  globalThis.fetch = realFetch;
});

// Each reply is a status (e.g. 503), a text, or "timeout". Returns the list of calls.
function fakeGoogle(...replies: (number | string)[]) {
  const calls: { url: string; init: RequestInit }[] = [];
  globalThis.fetch = (async (url: string, init: RequestInit) => {
    const reply = replies[calls.length];
    calls.push({ url, init });
    if (reply === undefined) throw new Error("more calls than expected");
    if (reply === "timeout") throw new DOMException("timed out", "TimeoutError");
    if (typeof reply === "number") return new Response("{}", { status: reply });
    const parts = [{ text: "rough work", thought: true }, { text: reply }];
    return Response.json({ candidates: [{ content: { parts } }] });
  }) as typeof fetch;
  return calls;
}

const modelOf = (call: { url: string }) => call.url.split("/models/")[1].split(":")[0];

test("without a key, the AI is unavailable and nobody is called", async () => {
  const calls = fakeGoogle();
  for (const noKey of [{}, { ALLOW_MOCK: "" }, { ALLOW_MOCK: "false" }]) {
    await assert.rejects(getFix(req, noKey), AIUnavailableError);
  }
  assert.equal(calls.length, 0);
});

test("ALLOW_MOCK gives the fake answer, but only without a key", async () => {
  const calls = fakeGoogle(JSON.stringify(good));
  assert.equal((await getFix(req, { ...env, ALLOW_MOCK: "true" })).provider, "gemini");
  assert.equal(calls.length, 1);

  const result = await getFix(req, { ALLOW_MOCK: "true" });
  assert.equal(result.provider, "mock");
  for (const field of ["explanation", "fix", "corrected_code"] as const) {
    assert.notEqual(result[field], "");
  }
  assert.equal(calls.length, 1);
});

test("a good reply is returned, without Gemma's thinking", async () => {
  const calls = fakeGoogle(JSON.stringify(good));
  const result = await getFix(req, env);
  assert.deepEqual(result, { ...good, corrected_code: good.corrected_code + "\n", provider: "gemini" });
  assert.equal(calls.length, 1);
});

test("the key is sent in a header, never in the address or the prompt", async () => {
  const calls = fakeGoogle(JSON.stringify(good));
  await getFix(req, env);
  assert.equal(new Headers(calls[0].init.headers).get("x-goog-api-key"), "test-key");
  assert.ok(!calls[0].url.includes("test-key"));
  assert.ok(!String(calls[0].init.body).includes("test-key"));
});

test("if the first model fails in any way, the second one is asked", async () => {
  for (const problem of [503, 429, 404, "timeout", "not json"]) {
    const calls = fakeGoogle(problem, JSON.stringify(good));
    assert.equal((await getFix(req, env)).provider, "gemini");
    assert.deepEqual(calls.map(modelOf), ["gemma-4-26b-a4b-it", "gemma-4-31b-it"]);
  }
});

test("AIUnavailableError when every model fails, after one try each", async () => {
  const calls = fakeGoogle(503, "{}");
  await assert.rejects(getFix(req, env), AIUnavailableError);
  assert.equal(calls.length, 2);
});

test("the models can be changed with settings", async () => {
  const calls = fakeGoogle(503, JSON.stringify(good));
  await getFix(req, { ...env, GEMINI_MODEL: "first", GEMINI_BACKUP_MODEL: "second" });
  assert.deepEqual(calls.map(modelOf), ["first", "second"]);
});

test("hint mode returns the hint in fix, and nothing else", async () => {
  const calls = fakeGoogle("not json", JSON.stringify({ hint: " Look at line 1. What does p point to? " }));
  const result = await getFix({ ...req, mode: "hint" }, env);
  assert.deepEqual(result, {
    explanation: "",
    fix: "Look at line 1. What does p point to?",
    corrected_code: "",
    provider: "gemini",
  });
  const body = JSON.parse(String(calls[1].init.body));
  assert.deepEqual(body.generationConfig.responseJsonSchema.required, ["hint"]);
});

test("parseHint refuses empty hints and blocks of code", () => {
  for (const hint of [undefined, null, "", "  ", "Try this:\n```c\nint x;\n```"]) {
    assert.equal(parseHint(JSON.stringify({ hint })), null);
  }
});

test("the hint prompt has the program and the crash, and asks not to give the answer", () => {
  const { prompt } = buildHintQuestion({ ...req, mode: "hint" });
  for (const text of [req.source, "SIGSEGV", "in main at line 1", "do not say how to fix it"]) {
    assert.ok(prompt.includes(text), text);
  }
});

test("parseFix refuses unusable replies", () => {
  const bad = [
    "",
    "null",
    "[]",
    "{}",
    JSON.stringify({ ...good, fix: undefined }),
    JSON.stringify({ ...good, explanation: "  " }),
    JSON.stringify({ ...good, corrected_code: null }),
    JSON.stringify({ ...good, corrected_code: "*p = 42;" }), // only a piece of the program
  ];
  for (const text of bad) {
    assert.equal(parseFix(text, req.source), null, text);
  }
});

test("parseFix removes ``` marks", () => {
  const fenced = { ...good, corrected_code: "```c\n" + good.corrected_code + "\n```" };
  const answer = parseFix("```json\n" + JSON.stringify(fenced) + "\n```", req.source);
  assert.equal(answer?.corrected_code, good.corrected_code + "\n");
});

test("parseFix deletes old lines that the AI left as comments, and keeps all other comments", () => {
  const source = "int main(void) {\n  // free(q);\n  free(p);\n  free(q);\n  free(p);\n  return 0;\n}";
  const kept = "int main(void) {\n  // free(q);\n  free(p); // once\n  // p is free now;\n  free(q);\n";
  const code = kept + "  // free(p); // removed double free\n  //free(p);\n  return 0;\n}";
  const answer = parseFix(JSON.stringify({ ...good, corrected_code: code }), source);
  assert.equal(answer?.corrected_code, kept + "  return 0;\n}\n");
});

test("the prompt has the program, the crash and at most 15 frames", () => {
  const frames = Array.from({ length: 30 }, (_, i) => ({ function: `f${i}`, file: "a.c", line: i + 1 }));
  const { prompt } = buildFixQuestion({
    ...req,
    compiler_output: "warning: something odd",
    crash_report: { ...req.crash_report, frames, warnings: ["Pointer 'p' is NULL"] } as FixRequest["crash_report"],
  });
  for (const text of [req.source, "SIGSEGV", "in main at line 1", "Pointer 'p' is NULL", "something odd", "in f14 "]) {
    assert.ok(prompt.includes(text), text);
  }
  assert.ok(!prompt.includes("in f15 "));
});

test("missing values never show up as null or undefined in the prompt", () => {
  const unknown: Frame = { function: null, file: null, line: null };
  for (const crash_frame of [null, unknown]) {
    const { prompt } = buildFixQuestion({
      ...req,
      crash_report: { ...req.crash_report, raw_signal: null, crash_frame, frames: [unknown] } as FixRequest["crash_report"],
    });
    assert.ok(!/\bnull\b|undefined/.test(prompt));
  }
});
