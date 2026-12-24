import assert from "node:assert/strict";
import { test } from "node:test";
import app, { createApp } from "../src/index.ts";
import { testEnv } from "./helpers.ts";
import { AIUnavailableError, type FixResult } from "../src/ai/index.ts";

const request = {
  language: "c",
  source: "int main(void) { int *p = 0; *p = 42; }",
  crash_report: {
    signal: "SIGSEGV",
    raw_signal: 11,
    description: "Segmentation fault",
    debugger: "gdb",
    crash_frame: { function: "main", file: "null_deref_buggy.c", line: 1 },
    frames: [{ function: "main", file: "null_deref_buggy.c", line: 1 }],
    warnings: [],
  },
  compiler_output: "",
  mode: "fix",
  platform: "linux",
  client_version: "0.1.0",
};

function post(body: string, server = app) {
  return server.request(
    "/v1/fix",
    { method: "POST", headers: { "Content-Type": "application/json" }, body },
    testEnv(), // the Worker's env: no AI keys, a fresh rate limiter
  );
}

test("POST /v1/fix returns getFix's answer with 200", async () => {
  const answer: FixResult = {
    explanation: "Test explanation",
    fix: "Test fix",
    corrected_code: "int main(void) { return 0; }",
    provider: "test",
  };
  let received: unknown;
  const server = createApp(async (req) => {
    received = req;
    return answer;
  });

  const res = await post(JSON.stringify(request), server);

  assert.equal(res.status, 200);
  assert.deepEqual(await res.json(), answer);
  assert.deepEqual(received, request); // getFix got the parsed body
});

test("POST /v1/fix returns 503 when getFix throws AIUnavailableError", async () => {
  const server = createApp(async () => {
    throw new AIUnavailableError("every provider failed");
  });

  const res = await post(JSON.stringify(request), server);

  assert.equal(res.status, 503);
  assert.deepEqual(await res.json(), {
    error: "AI is busy right now, please try again later",
  });
});

test("POST /v1/fix returns 500 without details on any other error", async () => {
  const server = createApp(async () => {
    throw new Error("secret internal detail");
  });

  const res = await post(JSON.stringify(request), server);

  assert.equal(res.status, 500);
  const body = await res.json();
  assert.deepEqual(body, { error: "Something went wrong on the server" });
  assert.ok(!JSON.stringify(body).includes("secret internal detail"));
});

test("POST /v1/fix with invalid JSON returns 400", async () => {
  const res = await post("{not json");

  assert.equal(res.status, 400);
  assert.deepEqual(await res.json(), { error: "invalid JSON" });
});
