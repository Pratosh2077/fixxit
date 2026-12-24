import assert from "node:assert/strict";
import { test } from "node:test";
import { createApp } from "../src/index.ts";
import { testEnv } from "./helpers.ts";
import { MAX_BODY_BYTES, MAX_SOURCE_BYTES, validateFixRequest } from "../src/validate.ts";

// A fresh, fully valid request. Each test changes one thing in it.
function goodRequest(): any {
  return {
    language: "c",
    source: "int main(void) { int *p = 0; *p = 42; }",
    crash_report: {
      signal: "SIGSEGV",
      raw_signal: 11,
      description: "Segmentation fault",
      debugger: "gdb",
      crash_frame: {
        function: "main",
        file: "null_deref_buggy.c",
        line: 1,
        locals: { p: "0x0 (NULL)" },
      },
      frames: [
        { function: "main", file: "null_deref_buggy.c", line: 1, locals: { p: "0x0 (NULL)" } },
      ],
      warnings: [],
    },
    compiler_output: "",
    mode: "fix",
    platform: "linux",
    client_version: "0.1.0",
  };
}

// A fresh, fully valid retry request.
function goodRetry(): any {
  const r = goodRequest();
  r.mode = "retry";
  r.previous_code = "int main(void) { int *p = 0; if (p) *p = 42; }";
  r.problem = "crash";
  r.attempt = 1;
  return r;
}

function frame() {
  return { function: "f", file: "a.c", line: 1 };
}

// Sends a raw body through the real route. getFix is a fake that records
// whether it was called, so we can check bad requests never reach the AI.
async function post(body: string, headers: Record<string, string> = {}) {
  let aiCalled = false;
  const server = createApp(async () => {
    aiCalled = true;
    return { explanation: "e", fix: "f", corrected_code: "c", provider: "test" };
  });
  const res = await server.request(
    "/v1/fix",
    { method: "POST", headers: { "Content-Type": "application/json", ...headers }, body },
    testEnv(), // the Worker's env: no AI keys, a fresh rate limiter
  );
  return { status: res.status, json: await res.json(), aiCalled };
}

// ---------- Good requests ----------

test("a valid request passes and reaches getFix", async () => {
  const res = await post(JSON.stringify(goodRequest()));
  assert.equal(res.status, 200);
  assert.equal(res.aiCalled, true);
});

test("valid edge cases pass", () => {
  const cases: Record<string, (r: any) => void> = {
    "language cpp": (r) => { r.language = "cpp"; },
    "mode hint": (r) => { r.mode = "hint"; },
    "platform macos": (r) => { r.platform = "macos"; },
    "debugger lldb": (r) => { r.crash_report.debugger = "lldb"; },
    "any signal name": (r) => { r.crash_report.signal = "SIGSOMETHINGNEW"; },
    "raw_signal null": (r) => { r.crash_report.raw_signal = null; },
    "crash_frame null and no frames": (r) => {
      r.crash_report.crash_frame = null;
      r.crash_report.frames = [];
    },
    "frame fields null, no locals (built without -g)": (r) => {
      r.crash_report.crash_frame = { function: null, file: null, line: null };
    },
    "empty locals": (r) => { r.crash_report.crash_frame.locals = {}; },
    "exactly 30 frames": (r) => { r.crash_report.frames = Array.from({ length: 30 }, frame); },
    "warnings with text": (r) => { r.crash_report.warnings = ["Stack trace truncated"]; },
    "source_context present": (r) => { r.crash_report.source_context = "> 1: *p = 42;"; },
    "source exactly 51,200 bytes": (r) => { r.source = "x".repeat(MAX_SOURCE_BYTES); },
    "unknown fields everywhere": (r) => {
      r.extra = 1;
      r.crash_report.extra = 2;
      r.crash_report.crash_frame.extra = 3;
    },
  };
  for (const [name, change] of Object.entries(cases)) {
    const r = goodRequest();
    change(r);
    const result = validateFixRequest(r);
    assert.equal(result.ok, true, `${name}: ${JSON.stringify(result)}`);
  }
});

// ---------- Body size and JSON (through the real route) ----------

test("body over 512 KB returns 413, counting the real bytes", async () => {
  // No Content-Length header here, so only the real byte count can catch it.
  const res = await post("x".repeat(MAX_BODY_BYTES + 1));
  assert.equal(res.status, 413);
  assert.deepEqual(res.json, { error: "request is larger than 512 KB" });
  assert.equal(res.aiCalled, false);
});

test("body of exactly 512 KB is accepted", async () => {
  const r = goodRequest();
  r.padding = "";
  const padding = MAX_BODY_BYTES - Buffer.byteLength(JSON.stringify(r));
  r.padding = "x".repeat(padding);
  assert.equal(Buffer.byteLength(JSON.stringify(r)), MAX_BODY_BYTES);

  const res = await post(JSON.stringify(r));
  assert.equal(res.status, 200);
});

test("Content-Length over 512 KB returns 413 without reading the body", async () => {
  const res = await post("{}", { "Content-Length": String(MAX_BODY_BYTES + 1) });
  assert.equal(res.status, 413);
});

test("size is checked before JSON", async () => {
  const res = await post("{not json" + "x".repeat(MAX_BODY_BYTES));
  assert.equal(res.status, 413);
});

test("invalid JSON returns 400", async () => {
  const res = await post("{not json");
  assert.equal(res.status, 400);
  assert.deepEqual(res.json, { error: "invalid JSON" });
  assert.equal(res.aiCalled, false);
});

test("empty body returns 400 invalid JSON", async () => {
  const res = await post("");
  assert.equal(res.status, 400);
  assert.deepEqual(res.json, { error: "invalid JSON" });
});

test("JSON that is not an object returns 400", async () => {
  for (const body of ["[1, 2]", '"text"', "42", "null"]) {
    const res = await post(body);
    assert.equal(res.status, 400, body);
    assert.deepEqual(res.json, { error: "request body must be a JSON object" }, body);
  }
});

// ---------- One bad request per rule ----------

// [what is wrong, how to break the good request, expected status, expected message]
const badCases: [string, (r: any) => void, number, string][] = [
  // Top-level fields
  ["language missing", (r) => { delete r.language; }, 400, "language is missing"],
  ["language null", (r) => { r.language = null; }, 400, 'language must be "c" or "cpp"'],
  ["language wrong", (r) => { r.language = "python"; }, 400, 'language must be "c" or "cpp"'],
  ["source missing", (r) => { delete r.source; }, 400, "source is missing"],
  ["source not a string", (r) => { r.source = 42; }, 400, "source must be a string"],
  ["crash_report missing", (r) => { delete r.crash_report; }, 400, "crash_report is missing"],
  ["crash_report null", (r) => { r.crash_report = null; }, 400, "crash_report must be an object"],
  ["crash_report a list", (r) => { r.crash_report = []; }, 400, "crash_report must be an object"],
  ["compiler_output missing", (r) => { delete r.compiler_output; }, 400, "compiler_output is missing"],
  ["compiler_output null", (r) => { r.compiler_output = null; }, 400, "compiler_output must be a string"],
  ["mode wrong", (r) => { r.mode = "again"; }, 400, 'mode must be "fix", "hint" or "retry"'],
  ["platform wrong", (r) => { r.platform = "android"; }, 400, 'platform must be "linux" or "macos"'],
  ["platform windows (no longer supported)", (r) => { r.platform = "windows"; }, 400,
    'platform must be "linux" or "macos"'],
  ["client_version not a string", (r) => { r.client_version = 1; }, 400,
    "client_version must be a string"],

  // Source size: bytes in UTF-8, not characters ("é" is 2 bytes)
  ["source over 51,200 bytes", (r) => { r.source = "x".repeat(MAX_SOURCE_BYTES + 1); }, 413,
    "source is larger than 50 KB"],
  ["source over the limit in UTF-8 bytes only", (r) => { r.source = "é".repeat(25_601); }, 413,
    "source is larger than 50 KB"],

  // Order: a wrong field is reported before a too-big source
  ["wrong field before big source", (r) => {
    r.source = "x".repeat(MAX_SOURCE_BYTES + 1);
    r.mode = "fast";
  }, 400, 'mode must be "fix", "hint" or "retry"'],

  // The program did not crash
  ["signal null", (r) => { r.crash_report = { signal: null, exit_code: 0 }; }, 400,
    "crash_report.signal is null: the program did not crash, so there is nothing to fix"],

  // Crash report shape
  ["signal missing", (r) => { delete r.crash_report.signal; }, 400, "crash_report.signal is missing"],
  ["signal not a string", (r) => { r.crash_report.signal = 11; }, 400,
    "crash_report.signal must be a string"],
  ["raw_signal missing", (r) => { delete r.crash_report.raw_signal; }, 400,
    "crash_report.raw_signal is missing"],
  ["raw_signal text", (r) => { r.crash_report.raw_signal = "11"; }, 400,
    "crash_report.raw_signal must be a number or null"],
  ["description missing", (r) => { delete r.crash_report.description; }, 400,
    "crash_report.description is missing"],
  ["description null", (r) => { r.crash_report.description = null; }, 400,
    "crash_report.description must be a string"],
  ["debugger wrong", (r) => { r.crash_report.debugger = "windbg"; }, 400,
    'crash_report.debugger must be "gdb" or "lldb"'],
  ["crash_frame missing", (r) => { delete r.crash_report.crash_frame; }, 400,
    "crash_report.crash_frame is missing"],
  ["crash_frame text", (r) => { r.crash_report.crash_frame = "main"; }, 400,
    "crash_report.crash_frame must be an object or null"],
  ["frames missing", (r) => { delete r.crash_report.frames; }, 400, "crash_report.frames is missing"],
  ["frames not a list", (r) => { r.crash_report.frames = {}; }, 400,
    "crash_report.frames must be an array"],
  ["31 frames", (r) => { r.crash_report.frames = Array.from({ length: 31 }, frame); }, 400,
    "crash_report.frames must have at most 30 frames"],
  ["a frame that is null", (r) => { r.crash_report.frames = [frame(), null]; }, 400,
    "crash_report.frames[1] must be an object"],
  ["warnings missing", (r) => { delete r.crash_report.warnings; }, 400,
    "crash_report.warnings is missing"],
  ["warnings not a list", (r) => { r.crash_report.warnings = "none"; }, 400,
    "crash_report.warnings must be an array"],
  ["a warning that is not text", (r) => { r.crash_report.warnings = ["ok", 5]; }, 400,
    "crash_report.warnings[1] must be a string"],
  ["source_context not text", (r) => { r.crash_report.source_context = 5; }, 400,
    "crash_report.source_context must be a string"],

  // Frame shape (crash_frame and frames[] use the same rules)
  ["frame function missing", (r) => { delete r.crash_report.crash_frame.function; }, 400,
    "crash_report.crash_frame.function is missing"],
  ["frame function a number", (r) => { r.crash_report.crash_frame.function = 1; }, 400,
    "crash_report.crash_frame.function must be a string or null"],
  ["frame file missing", (r) => { delete r.crash_report.frames[0].file; }, 400,
    "crash_report.frames[0].file is missing"],
  ["frame file a number", (r) => { r.crash_report.frames[0].file = 3; }, 400,
    "crash_report.frames[0].file must be a string or null"],
  ["frame line missing", (r) => { delete r.crash_report.crash_frame.line; }, 400,
    "crash_report.crash_frame.line is missing"],
  ["frame line text", (r) => { r.crash_report.frames[0].line = "27"; }, 400,
    "crash_report.frames[0].line must be a number or null"],
  ["locals not an object", (r) => { r.crash_report.crash_frame.locals = ["p"]; }, 400,
    "crash_report.crash_frame.locals must be an object"],
  ["locals null", (r) => { r.crash_report.frames[0].locals = null; }, 400,
    "crash_report.frames[0].locals must be an object"],
  ["a local that is not text", (r) => { r.crash_report.crash_frame.locals = { count: 10 }; }, 400,
    'crash_report.crash_frame.locals["count"] must be a string'],
];

for (const [name, change, status, error] of badCases) {
  test(`bad request: ${name} -> ${status}`, () => {
    const r = goodRequest();
    change(r);
    assert.deepEqual(validateFixRequest(r), { ok: false, status, error });
  });
}

test("a bad request never reaches getFix", async () => {
  const r = goodRequest();
  r.mode = "fast";
  const res = await post(JSON.stringify(r));
  assert.equal(res.status, 400);
  assert.deepEqual(res.json, { error: 'mode must be "fix", "hint" or "retry"' });
  assert.equal(res.aiCalled, false);
});

// ---------- Retry mode ----------

test("valid retry requests pass", () => {
  const cases: Record<string, (r: any) => void> = {
    "problem crash, attempt 1": () => {},
    "problem compile": (r) => { r.problem = "compile"; r.compiler_output = "error: expected ';'"; },
    "problem timeout": (r) => { r.problem = "timeout"; },
    "attempt 2": (r) => { r.attempt = 2; },
    "previous_code exactly 51,200 bytes": (r) => { r.previous_code = "x".repeat(MAX_SOURCE_BYTES); },
    "empty previous_code": (r) => { r.previous_code = ""; },
  };
  for (const [name, change] of Object.entries(cases)) {
    const r = goodRetry();
    change(r);
    const result = validateFixRequest(r);
    assert.equal(result.ok, true, `${name}: ${JSON.stringify(result)}`);
  }
});

test("retry fields are ignored when mode is not retry", () => {
  for (const mode of ["fix", "hint"]) {
    const r = goodRequest();
    r.mode = mode;
    r.previous_code = 123; // all wrong, but ignored like unknown fields
    r.problem = "nonsense";
    r.attempt = 99;
    assert.equal(validateFixRequest(r).ok, true, mode);
  }
});

const badRetryCases: [string, (r: any) => void, number, string][] = [
  ["previous_code missing", (r) => { delete r.previous_code; }, 400, "previous_code is missing"],
  ["previous_code null", (r) => { r.previous_code = null; }, 400, "previous_code must be a string"],
  ["previous_code not text", (r) => { r.previous_code = 42; }, 400, "previous_code must be a string"],
  ["previous_code over 51,200 bytes", (r) => { r.previous_code = "x".repeat(MAX_SOURCE_BYTES + 1); },
    413, "previous_code is larger than 50 KB"],
  ["previous_code over the limit in UTF-8 bytes only", (r) => { r.previous_code = "é".repeat(25_601); },
    413, "previous_code is larger than 50 KB"],
  ["problem missing", (r) => { delete r.problem; }, 400, "problem is missing"],
  ["problem wrong", (r) => { r.problem = "wrong output"; }, 400,
    'problem must be "crash", "compile" or "timeout"'],
  ["attempt missing", (r) => { delete r.attempt; }, 400, "attempt is missing"],
  ["attempt 0", (r) => { r.attempt = 0; }, 400, "attempt must be 1 or 2"],
  ["attempt 3", (r) => { r.attempt = 3; }, 400, "attempt must be 1 or 2"],
  ["attempt as text", (r) => { r.attempt = "1"; }, 400, "attempt must be 1 or 2"],
  ["attempt 1.5", (r) => { r.attempt = 1.5; }, 400, "attempt must be 1 or 2"],

  // crash_report is still required and must be a crash, for every problem
  ["crash_report missing (compile)", (r) => { r.problem = "compile"; delete r.crash_report; }, 400,
    "crash_report is missing"],
  ["crash_report missing (timeout)", (r) => { r.problem = "timeout"; delete r.crash_report; }, 400,
    "crash_report is missing"],
  ["crash_report not a crash (timeout)", (r) => {
    r.problem = "timeout";
    r.crash_report = { signal: null, exit_code: 0 };
  }, 400, "crash_report.signal is null: the program did not crash, so there is nothing to fix"],
  ["crash_report wrong shape (crash)", (r) => { delete r.crash_report.frames; }, 400,
    "crash_report.frames is missing"],

  // Order: wrong fields (400) before sizes (413); source size before previous_code size
  ["wrong retry field before big previous_code", (r) => {
    r.previous_code = "x".repeat(MAX_SOURCE_BYTES + 1);
    r.attempt = 3;
  }, 400, "attempt must be 1 or 2"],
  ["big source before big previous_code", (r) => {
    r.source = "x".repeat(MAX_SOURCE_BYTES + 1);
    r.previous_code = "x".repeat(MAX_SOURCE_BYTES + 1);
  }, 413, "source is larger than 50 KB"],
  ["big previous_code before a bad crash report", (r) => {
    r.previous_code = "x".repeat(MAX_SOURCE_BYTES + 1);
    delete r.crash_report.frames;
  }, 413, "previous_code is larger than 50 KB"],
];

for (const [name, change, status, error] of badRetryCases) {
  test(`bad retry request: ${name} -> ${status}`, () => {
    const r = goodRetry();
    change(r);
    assert.deepEqual(validateFixRequest(r), { ok: false, status, error });
  });
}

test("a valid retry request reaches getFix with all its fields", async () => {
  let received: any;
  const server = createApp(async (req) => {
    received = req;
    return { explanation: "e", fix: "f", corrected_code: "c", provider: "test" };
  });
  const r = goodRetry();
  const res = await server.request(
    "/v1/fix",
    { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(r) },
    testEnv(),
  );
  assert.equal(res.status, 200);
  assert.deepEqual(received, r);
});
