import assert from "node:assert/strict";
import { test } from "node:test";
import { createApp } from "../src/index.ts";
import { AIUnavailableError, type FixResult } from "../src/ai/index.ts";
import { testEnv } from "./helpers.ts";

// Unique text in every private field, so we can search the logs for it.
const SOURCE_LINE = "char *SOURCE_LINE_MARKER = 0;";
const SOURCE = `#include <stdio.h>\nint main(void) {\n    ${SOURCE_LINE}\n    *SOURCE_LINE_MARKER = 1;\n}\n`;
const PREVIOUS = "int main(void) { /* PREVIOUS_CODE_MARKER */ return 0; }";
const COMPILER = "warning: COMPILER_OUTPUT_MARKER";
const LOCAL_VALUE = "0x0 LOCALS_MARKER";
const IP = "203.0.113.77";
const GROQ_KEY = "gsk_GROQ_KEY_MARKER";
const GEMINI_KEY = "AIza_GEMINI_KEY_MARKER";
const PRIVATE = [SOURCE, SOURCE_LINE, "SOURCE_LINE_MARKER", "PREVIOUS_CODE_MARKER",
  "COMPILER_OUTPUT_MARKER", "LOCALS_MARKER", IP, GROQ_KEY, GEMINI_KEY];

function retryRequest(): any {
  return {
    language: "c",
    source: SOURCE,
    crash_report: {
      signal: "SIGSEGV",
      raw_signal: 11,
      description: "Segmentation fault",
      debugger: "gdb",
      crash_frame: { function: "main", file: "a.c", line: 3, locals: { SOURCE_LINE_MARKER: LOCAL_VALUE } },
      frames: [{ function: "main", file: "a.c", line: 3, locals: { SOURCE_LINE_MARKER: LOCAL_VALUE } }],
      warnings: [],
    },
    compiler_output: COMPILER,
    mode: "retry",
    platform: "linux",
    client_version: "0.1.0",
    previous_code: PREVIOUS,
    problem: "crash",
    attempt: 1,
  };
}

const answer: FixResult = { explanation: "e", fix: "f", corrected_code: "c", provider: "groq" };

// Sends one request and returns everything that was logged.
async function logsFor(t: any, fix: () => Promise<FixResult>, body = JSON.stringify(retryRequest()), envExtra = {}) {
  const log = t.mock.method(console, "log", () => {});
  const error = t.mock.method(console, "error", () => {});
  const server = createApp(fix);
  const env = testEnv({ GROQ_API_KEY: GROQ_KEY, GEMINI_API_KEY: GEMINI_KEY, ...envExtra });
  const res = await server.request(
    "/v1/fix",
    { method: "POST", headers: { "Content-Type": "application/json", "CF-Connecting-IP": IP }, body },
    env,
  );
  const lines = [...log.mock.calls, ...error.mock.calls].map((call: any) => call.arguments.join(" "));
  return { status: res.status, lines, errorLines: error.mock.calls.length };
}

function assertNothingPrivate(lines: string[]) {
  for (const line of lines) {
    for (const text of PRIVATE) {
      assert.ok(!line.includes(text), `log line contains private text ${JSON.stringify(text)}:\n${line}`);
    }
  }
}

test("200: one short line with status, mode, language, size, provider and time", async (t) => {
  const { status, lines } = await logsFor(t, async () => answer);
  assert.equal(status, 200);
  assert.equal(lines.length, 1);
  const bytes = Buffer.byteLength(SOURCE);
  assert.match(lines[0], new RegExp(`^POST /v1/fix 200 mode=retry language=c source_bytes=${bytes} provider=groq ms=\\d+$`));
  assertNothingPrivate(lines);
});

test("400: no request details are known, so they are '-'", async (t) => {
  const bad = retryRequest();
  bad.mode = SOURCE; // a client could put anything in a field
  const { status, lines } = await logsFor(t, async () => answer, JSON.stringify(bad));
  assert.equal(status, 400);
  assert.match(lines[0], /^POST \/v1\/fix 400 mode=- language=- source_bytes=- provider=- ms=\d+$/);
  assertNothingPrivate(lines);
});

test("413, 429 and 503 lines never contain private data", async (t) => {
  const big = retryRequest();
  big.source = SOURCE + "x".repeat(60_000);
  const tooBig = await logsFor(t, async () => answer, JSON.stringify(big));
  assert.equal(tooBig.status, 413);
  assertNothingPrivate(tooBig.lines);

  const limited = await logsFor(t, async () => answer, undefined, { RATE_LIMIT_PER_MINUTE: 0 });
  assert.equal(limited.status, 429);
  assertNothingPrivate(limited.lines);

  const busy = await logsFor(t, async () => {
    throw new AIUnavailableError(`every model failed for ${SOURCE}`);
  });
  assert.equal(busy.status, 503);
  assert.equal(busy.errorLines, 1); // 5xx goes to console.error
  assert.ok(!busy.lines[0].includes("error="), "503 does not log the error message");
  assertNothingPrivate(busy.lines);
});

test("500: logs only the error name, never its message", async (t) => {
  const { status, lines, errorLines } = await logsFor(t, async () => {
    // The worst case: an error message full of private data.
    throw new TypeError(
      `cannot read at line: ${SOURCE_LINE}\nwhole program: ${SOURCE}\n` +
        `previous: ${PREVIOUS} compiler: ${COMPILER} local: ${LOCAL_VALUE} ` +
        `ip: ${IP} keys: ${GROQ_KEY} ${GEMINI_KEY}`,
    );
  });

  assert.equal(status, 500);
  assert.equal(lines.length, 1);
  assert.equal(errorLines, 1);
  assert.match(lines[0], /^POST \/v1\/fix 500 mode=retry language=c source_bytes=\d+ provider=- ms=\d+ error=TypeError$/);
  assert.ok(!lines[0].includes("message="), "the error message is not logged");
  assert.ok(!lines[0].includes("cannot read"), "no words from the error message");
  assertNothingPrivate(lines);
});
