import assert from "node:assert/strict";
import { afterEach, test } from "node:test";
import { AIUnavailableError, getFix } from "../src/ai/index.ts";
import type { FixRequest } from "../src/types.ts";

const req: FixRequest = {
  language: "c",
  source: "int main(void) { int *p = 0; *p = 42; }",
  crash_report: {
    signal: "SIGSEGV",
    raw_signal: 11,
    description: "Segmentation fault",
    debugger: "gdb",
    crash_frame: null,
    frames: [],
    warnings: [],
  },
  compiler_output: "",
  mode: "fix",
  platform: "linux",
  client_version: "0.1.0",
};

const good = JSON.stringify({
  explanation: "p is NULL.",
  fix: "Point p at a real int.",
  corrected_code: "int main(void) { int x; int *p = &x; *p = 42; }",
});
const env = { GROQ_API_KEY: "groq-key", GEMINI_API_KEY: "gemini-key" };
const GROQ = ["openai/gpt-oss-120b", "openai/gpt-oss-20b", "qwen/qwen3.8-27b"];
const GEMMA = ["gemma-4-26b-a4b-it", "gemma-4-31b-it"];

// No test calls the real AI: fetch is replaced by a list of prepared replies.
const realFetch = globalThis.fetch;
afterEach(() => {
  globalThis.fetch = realFetch;
});

// Each reply is a status (e.g. 429), a text, or "timeout". Returns the models that were asked.
function fakeAIs(...replies: (number | string)[]) {
  const asked: string[] = [];
  const requests: { url: string; init: RequestInit }[] = [];
  globalThis.fetch = (async (url: string, init: RequestInit) => {
    const isGroq = url.startsWith("https://api.groq.com/");
    const reply = replies[asked.length];
    asked.push(isGroq ? JSON.parse(String(init.body)).model : url.split("/models/")[1].split(":")[0]);
    requests.push({ url, init });
    if (reply === undefined) throw new Error("more calls than expected");
    if (reply === "timeout") throw new DOMException("timed out", "TimeoutError");
    if (typeof reply === "number") return new Response("{}", { status: reply });
    return isGroq
      ? Response.json({ choices: [{ message: { content: reply } }] })
      : Response.json({ candidates: [{ content: { parts: [{ text: reply }] } }] });
  }) as typeof fetch;
  return { asked, requests };
}

test("Groq is asked first, and one good answer is enough", async () => {
  const { asked } = fakeAIs(good);
  assert.equal((await getFix(req, env)).provider, "groq");
  assert.deepEqual(asked, [GROQ[0]]);
});

test("the Groq key is sent only to Groq, in a header", async () => {
  const { requests } = fakeAIs(429, 429, 429, good);
  await getFix(req, env);
  const groq = new Headers(requests[0].init.headers);
  assert.equal(groq.get("Authorization"), "Bearer groq-key");
  assert.ok(!String(requests[0].init.body).includes("groq-key"));
  const gemini = JSON.stringify([requests[3].url, requests[3].init]);
  assert.ok(!gemini.includes("groq-key"));
});

test("the next Groq model is asked after any problem", async () => {
  for (const problem of [429, 413, 503, "timeout", "not json", ""]) {
    const { asked } = fakeAIs(problem, good);
    assert.equal((await getFix(req, env)).provider, "groq");
    assert.deepEqual(asked, GROQ.slice(0, 2));
  }
});

test("Gemma answers when all Groq models are used up", async () => {
  const { asked } = fakeAIs(429, 429, 429, good);
  assert.equal((await getFix(req, env)).provider, "gemini");
  assert.deepEqual(asked, [...GROQ, GEMMA[0]]);
});

test("a user without Groq requests left goes straight to Gemma", async () => {
  const { asked } = fakeAIs(503, good);
  assert.equal((await getFix(req, env, { allowGroq: false })).provider, "gemini");
  assert.deepEqual(asked, GEMMA);
});

test("AIUnavailableError after one try for each of the 5 models", async () => {
  const { asked } = fakeAIs(429, 429, 429, 503, 503);
  await assert.rejects(getFix(req, env), AIUnavailableError);
  assert.deepEqual(asked, [...GROQ, ...GEMMA]);
});

test("it works with only a Groq key", async () => {
  const { asked } = fakeAIs(429, 429, 429);
  await assert.rejects(getFix(req, { GROQ_API_KEY: "groq-key" }), AIUnavailableError);
  assert.deepEqual(asked, GROQ);
});

test("the Groq models can be changed with a setting", async () => {
  const { asked } = fakeAIs(429, good);
  await getFix(req, { ...env, GROQ_MODELS: "model-a, model-b" });
  assert.deepEqual(asked, ["model-a", "model-b"]);
});

test("hints come from Groq too", async () => {
  const { asked, requests } = fakeAIs(JSON.stringify({ hint: "What does p point to?" }));
  const result = await getFix({ ...req, mode: "hint" }, env);
  assert.deepEqual(result, {
    explanation: "",
    fix: "What does p point to?",
    corrected_code: "",
    provider: "groq",
  });
  assert.deepEqual(asked, [GROQ[0]]);
  const { schema } = JSON.parse(String(requests[0].init.body)).response_format.json_schema;
  assert.deepEqual(schema.required, ["hint"]);
});
