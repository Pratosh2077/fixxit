import assert from "node:assert/strict";
import { afterEach, test } from "node:test";
import { getFix } from "../src/ai/index.ts";
import { buildFixQuestion, buildRetryQuestion } from "../src/ai/prompts.ts";
import type { RetryFixRequest } from "../src/types.ts";

const req: RetryFixRequest = {
  language: "c",
  source: "int main(void) { int *p = 0; *p = 42; }",
  crash_report: {
    signal: "SIGSEGV",
    raw_signal: 11,
    description: "Segmentation fault",
    debugger: "gdb",
    crash_frame: { function: "main", file: "a.c", line: 1 },
    frames: [],
    warnings: [],
  },
  compiler_output: "fixed.c:1:29: error: 'x' undeclared",
  mode: "retry",
  platform: "linux",
  client_version: "0.1.0",
  previous_code: "int main(void) { int *p = &x; *p = 42; }",
  problem: "compile",
  attempt: 1,
};

const reply = (corrected_code: string) =>
  JSON.stringify({ explanation: "p is NULL.", fix: "Point p at a real int.", corrected_code });
const good = "int main(void) { int x; int *p = &x; *p = 42; }";

// No test calls the real AI: fetch is replaced by a list of prepared replies.
const realFetch = globalThis.fetch;
afterEach(() => {
  globalThis.fetch = realFetch;
});

function fakeGroq(...replies: string[]) {
  const prompts: string[] = [];
  globalThis.fetch = (async (_url: string, init: RequestInit) => {
    const content = replies[prompts.length];
    prompts.push(JSON.parse(String(init.body)).messages[0].content);
    return Response.json({ choices: [{ message: { content } }] });
  }) as typeof fetch;
  return prompts;
}

test("a retry sends the retry prompt and returns a full fix", async () => {
  const prompts = fakeGroq(reply(good));
  const result = await getFix(req, { GROQ_API_KEY: "test-key" });
  assert.equal(result.corrected_code, good + "\n");
  assert.equal(result.provider, "groq");
  assert.deepEqual(prompts, [buildRetryQuestion(req).prompt]);
});

test("if a model gives the failed fix again, the next model is asked", async () => {
  const prompts = fakeGroq(reply(req.previous_code + "\n"), reply(good));
  const result = await getFix(req, { GROQ_API_KEY: "test-key" });
  assert.equal(result.corrected_code, good + "\n");
  assert.equal(prompts.length, 2);
});

test("the retry prompt has both programs, the crash and the compiler's errors", () => {
  const { prompt } = buildRetryQuestion(req);
  for (const text of [req.source, req.previous_code, "SIGSEGV", "'x' undeclared"]) {
    assert.ok(prompt.includes(text), text);
  }
});

test("the prompt says what went wrong, and which code the line numbers are about", () => {
  const cases = [
    ["crash", "still crashes", "failed_fix"],
    ["compile", "does not compile", "program"],
    ["timeout", "ran for too long", "program"],
  ] as const;
  for (const [problem, words, tag] of cases) {
    const { prompt } = buildRetryQuestion({ ...req, problem });
    assert.ok(prompt.includes(words), words);
    assert.ok(prompt.includes(`The crash report is about the code in <${tag}>`), problem);
  }
});

test("only the second retry asks for a different idea", () => {
  assert.ok(!buildRetryQuestion(req).prompt.includes("different idea"));
  assert.ok(buildRetryQuestion({ ...req, attempt: 2 }).prompt.includes("different idea"));
});

test("fix and retry both forbid made-up values", () => {
  for (const { prompt } of [buildRetryQuestion(req), buildFixQuestion({ ...req, mode: "fix" })]) {
    assert.ok(prompt.includes("Never change a bad number into a good one"));
  }
});
