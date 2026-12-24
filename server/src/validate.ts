// Checks the body of POST /v1/fix before it reaches the AI layer.
// The rules come from the "Server" and "Crash report" sections of docs/API.md.
//
// Every check function returns an error message (a string), or null when
// everything is fine, like a C function that returns NULL on success.
// `a ?? b` means "if a is null, try b", so a chain of ?? stops at the first error.

import type { FixRequest } from "./types.ts";

export const MAX_BODY_BYTES = 524_288; // 512 KB, the whole request
export const MAX_SOURCE_BYTES = 51_200; // 50 KB, the source field in UTF-8
export const MAX_FRAMES = 30;

const LANGUAGES = ["c", "cpp"];
const MODES = ["fix", "hint", "retry"];
const PLATFORMS = ["linux", "macos"];
const DEBUGGERS = ["gdb", "lldb"];
const PROBLEMS = ["crash", "compile", "timeout"]; // what went wrong with previous_code

export type ValidationResult =
  | { ok: true; request: FixRequest }
  | { ok: false; status: 400 | 413; error: string };

type Obj = Record<string, unknown>;
type Test = (value: unknown) => boolean;

// ---------- The whole check, in the order docs/API.md gives ----------

// Reads the request body and checks all of it.
export async function readFixRequest(req: Request): Promise<ValidationResult> {
  const bytes = await readBodyWithLimit(req, MAX_BODY_BYTES);
  if (bytes === null) return fail(413, "request is larger than 512 KB");

  const body = parseJson(bytes);
  if (body === undefined) return fail(400, "invalid JSON");

  return validateFixRequest(body);
}

// Checks a body that is already parsed from JSON.
export function validateFixRequest(body: unknown): ValidationResult {
  if (!isObject(body)) return fail(400, "request body must be a JSON object");

  const isRetry = body.mode === "retry";

  const fieldError = checkFields(body) ?? (isRetry ? checkRetryFields(body) : null);
  if (fieldError) return fail(400, fieldError);

  if (utf8Bytes(body.source as string) > MAX_SOURCE_BYTES) {
    return fail(413, "source is larger than 50 KB");
  }
  if (isRetry && utf8Bytes(body.previous_code as string) > MAX_SOURCE_BYTES) {
    return fail(413, "previous_code is larger than 50 KB");
  }

  // Every mode needs a crash: in retry mode it is the new crash ("crash"),
  // or the original one ("compile" and "timeout").
  const reportError = checkCrashReport(body.crash_report as Obj);
  if (reportError) return fail(400, reportError);

  // Safe: every field FixRequest needs was checked above.
  return { ok: true, request: body as unknown as FixRequest };
}

// ---------- Reading the body ----------

// Reads at most maxBytes. Returns null as soon as the body is bigger.
// We count the bytes that really arrive, so a wrong Content-Length can't fool us.
async function readBodyWithLimit(req: Request, maxBytes: number): Promise<Uint8Array | null> {
  // Quick exit when the client already says the body is too big.
  if (Number(req.headers.get("Content-Length")) > maxBytes) return null;
  if (req.body === null) return new Uint8Array(0);

  const chunks: Uint8Array[] = [];
  let total = 0;
  const reader = req.body.getReader();
  while (true) {
    const { done, value } = await reader.read();
    if (done) break;
    total += value.byteLength;
    if (total > maxBytes) {
      await reader.cancel(); // stop reading the rest
      return null;
    }
    chunks.push(value);
  }

  // Join the chunks into one block of bytes.
  const all = new Uint8Array(total);
  let offset = 0;
  for (const chunk of chunks) {
    all.set(chunk, offset);
    offset += chunk.byteLength;
  }
  return all;
}

// Returns the parsed value, or undefined if the bytes are not valid UTF-8 JSON.
function parseJson(bytes: Uint8Array): unknown {
  try {
    const text = new TextDecoder("utf-8", { fatal: true }).decode(bytes);
    return JSON.parse(text);
  } catch {
    return undefined;
  }
}

// ---------- Top-level fields ----------

function checkFields(body: Obj): string | null {
  return (
    checkField(body, "", "language", oneOf(LANGUAGES), words(LANGUAGES)) ??
    checkField(body, "", "source", isString, "a string") ??
    checkField(body, "", "crash_report", isObject, "an object") ??
    checkField(body, "", "compiler_output", isString, "a string") ??
    checkField(body, "", "mode", oneOf(MODES), words(MODES)) ??
    checkField(body, "", "platform", oneOf(PLATFORMS), words(PLATFORMS)) ??
    checkField(body, "", "client_version", isString, "a string")
  );
}

// Only checked when mode is "retry". In other modes these fields are
// ignored, like any unknown field.
function checkRetryFields(body: Obj): string | null {
  return (
    checkField(body, "", "previous_code", isString, "a string") ??
    checkField(body, "", "problem", oneOf(PROBLEMS), words(PROBLEMS)) ??
    checkField(body, "", "attempt", (value) => value === 1 || value === 2, "1 or 2")
  );
}

// ---------- Crash report ----------

function checkCrashReport(report: Obj): string | null {
  if (report.signal === null) {
    return "crash_report.signal is null: the program did not crash, so there is nothing to fix";
  }

  const p = "crash_report.";
  return (
    checkField(report, p, "signal", isString, "a string") ??
    checkField(report, p, "raw_signal", orNull(isNumber), "a number or null") ??
    checkField(report, p, "description", isString, "a string") ??
    checkField(report, p, "debugger", oneOf(DEBUGGERS), words(DEBUGGERS)) ??
    checkCrashFrame(report) ??
    checkFrames(report) ??
    checkWarnings(report) ??
    checkOptionalField(report, p, "source_context", isString, "a string")
  );
}

function checkCrashFrame(report: Obj): string | null {
  const error = checkField(report, "crash_report.", "crash_frame", orNull(isObject), "an object or null");
  if (error) return error;
  if (report.crash_frame === null) return null;
  return checkFrame(report.crash_frame, "crash_report.crash_frame");
}

function checkFrames(report: Obj): string | null {
  const error = checkField(report, "crash_report.", "frames", Array.isArray, "an array");
  if (error) return error;

  const frames = report.frames as unknown[];
  if (frames.length > MAX_FRAMES) {
    return `crash_report.frames must have at most ${MAX_FRAMES} frames`;
  }
  for (let i = 0; i < frames.length; i++) {
    const frameError = checkFrame(frames[i], `crash_report.frames[${i}]`);
    if (frameError) return frameError;
  }
  return null;
}

function checkFrame(frame: unknown, name: string): string | null {
  if (!isObject(frame)) return `${name} must be an object`;
  const p = `${name}.`;
  return (
    checkField(frame, p, "function", orNull(isString), "a string or null") ??
    checkField(frame, p, "file", orNull(isString), "a string or null") ??
    checkField(frame, p, "line", orNull(isNumber), "a number or null") ??
    checkLocals(frame, name)
  );
}

// locals is optional. When present, every value must be a string.
function checkLocals(frame: Obj, name: string): string | null {
  if (!Object.hasOwn(frame, "locals")) return null;
  if (!isObject(frame.locals)) return `${name}.locals must be an object`;
  for (const [variable, value] of Object.entries(frame.locals)) {
    if (!isString(value)) return `${name}.locals["${variable}"] must be a string`;
  }
  return null;
}

function checkWarnings(report: Obj): string | null {
  const error = checkField(report, "crash_report.", "warnings", Array.isArray, "an array");
  if (error) return error;

  const warnings = report.warnings as unknown[];
  for (let i = 0; i < warnings.length; i++) {
    if (!isString(warnings[i])) return `crash_report.warnings[${i}] must be a string`;
  }
  return null;
}

// ---------- Small helpers ----------

// A required field: it must be present and pass the test.
// `prefix` is put before the key in messages, e.g. "crash_report.".
function checkField(obj: Obj, prefix: string, key: string, test: Test, mustBe: string): string | null {
  if (!Object.hasOwn(obj, key)) return `${prefix}${key} is missing`;
  if (!test(obj[key])) return `${prefix}${key} must be ${mustBe}`;
  return null;
}

// An optional field: it may be missing, but if present it must pass the test.
function checkOptionalField(obj: Obj, prefix: string, key: string, test: Test, mustBe: string): string | null {
  if (!Object.hasOwn(obj, key)) return null;
  return checkField(obj, prefix, key, test, mustBe);
}

function isObject(value: unknown): value is Obj {
  return typeof value === "object" && value !== null && !Array.isArray(value);
}

function isString(value: unknown): boolean {
  return typeof value === "string";
}

function isNumber(value: unknown): boolean {
  return typeof value === "number";
}

// Makes a test that also accepts null.
function orNull(test: Test): Test {
  return (value) => value === null || test(value);
}

// Makes a test that accepts only these strings.
function oneOf(allowed: string[]): Test {
  return (value) => typeof value === "string" && allowed.includes(value);
}

// ["a", "b", "c"] -> '"a", "b" or "c"'
function words(allowed: string[]): string {
  const quoted = allowed.map((word) => `"${word}"`);
  return quoted.length === 1
    ? quoted[0]
    : `${quoted.slice(0, -1).join(", ")} or ${quoted[quoted.length - 1]}`;
}

function utf8Bytes(text: string): number {
  return new TextEncoder().encode(text).byteLength;
}

function fail(status: 400 | 413, error: string): ValidationResult {
  return { ok: false, status, error };
}
