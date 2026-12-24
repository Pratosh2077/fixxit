// Shared file: the routes and the AI layer both use it, so agree before changing it.
// The crash report types follow the "Crash report" section of docs/API.md.

// One stack frame (one function call) in the user's own code.
export interface Frame {
  function: string | null;          // null if GDB does not know it; C++ names include the class
  file: string | null;              // file name without its folder; null if built without -g
  line: number | null;              // starts at 1; null if built without -g
  locals?: Record<string, string>;  // variable name -> value as text
}

// The program crashed (signal is a string, e.g. "SIGSEGV").
export interface CrashedReport {
  signal: string;
  raw_signal: number | null;        // signal number on the user's computer; differs between OSes
  description: string;              // the signal in plain words, e.g. "Segmentation fault"
  debugger: "gdb" | "lldb";
  crash_frame: Frame | null;        // closest user-code frame; null if no user code was found
  frames: Frame[];                  // crash first, towards main; can be empty; at most 30
  warnings: string[];               // can be empty
  source_context?: string;          // numbered lines, ">" marks the crash
}

// The program ended by itself. Exactly these two fields.
export interface ExitedReport {
  signal: null;
  exit_code: number;                // any exit code, not only 0
}

// What the collector (the Python script in collector/) writes.
// Check `signal` to tell the two shapes apart:
//   if (report.signal === null) -> ExitedReport, else -> CrashedReport
export type CrashReport = CrashedReport | ExitedReport;

// The fields every POST /v1/fix body has, in every mode.
interface BaseFixRequest {
  language: "c" | "cpp";
  source: string;                   // always the user's ORIGINAL code, also in retry mode
  crash_report: CrashReport;        // always a crash (signal is not null); see docs/API.md
  // Compiler warnings/messages from the client (gcc/clang output).
  // Plain text, empty string if the compiler printed nothing.
  // In retry mode: the output for previous_code (for "compile", the errors).
  compiler_output: string;
  platform: "linux" | "macos";
  client_version: string;
}

// The first request for a program: a full fix, or only a hint.
export interface FirstFixRequest extends BaseFixRequest {
  mode: "fix" | "hint";
}

// Asking again because the last fix did not work.
export interface RetryFixRequest extends BaseFixRequest {
  mode: "retry";
  previous_code: string;                    // the fix that failed
  problem: "crash" | "compile" | "timeout"; // what went wrong with previous_code
  attempt: 1 | 2;                           // which retry this is
}

// The body the client sends to POST /v1/fix.
// Check `mode` to tell the two shapes apart:
//   if (req.mode === "retry") -> RetryFixRequest, else -> FirstFixRequest
export type FixRequest = FirstFixRequest | RetryFixRequest;

// The reply from POST /v1/fix when it works (status 200).
export interface FixResponse {
  explanation: string;
  fix: string;
  corrected_code: string;
  provider: string;          // which AI answered, e.g. "gemini", "groq" or "mock"
}

// The reply when something goes wrong (status 400, 413, 429 or 503).
export interface ErrorResponse {
  error: string;
}
