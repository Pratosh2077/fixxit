// One short, safe log line for each POST /v1/fix request.
//
// It may contain: status, mode, language, source size, provider, time, and for 500
// errors the error's name (e.g. "TypeError"). Never the error's message: it could
// quote anything, so no text we don't control reaches the log.
// It must never contain: source, previous_code, compiler_output, the crash report,
// the IP address or API keys.

import type { FixRequest } from "./types.ts";

// What the route found out while handling one request.
export interface FixLogInfo {
  request?: FixRequest; // set once the request passed validation
  provider?: string;    // set when the AI answered
  error?: unknown;      // set when there was an unexpected error (500)
}

// Example: "POST /v1/fix 200 mode=fix language=c source_bytes=1234 provider=groq ms=850"
export function logFix(status: number, info: FixLogInfo, ms: number): void {
  const req = info.request;
  let line =
    `POST /v1/fix ${status}` +
    ` mode=${req ? req.mode : "-"}` +
    ` language=${req ? req.language : "-"}` +
    ` source_bytes=${req ? utf8Bytes(req.source) : "-"}` +
    ` provider=${safeWord(info.provider)}` +
    ` ms=${ms}`;

  if (status === 500 && info.error !== undefined) {
    const name = info.error instanceof Error ? info.error.name : "unknown";
    line += ` error=${safeWord(name)}`;
  }

  if (status >= 500) console.error(line);
  else console.log(line);
}

// Letters, digits, "_" and "-" only, so a strange value can't break the line.
function safeWord(value: string | undefined): string {
  if (!value) return "-";
  return /^[A-Za-z0-9_-]{1,40}$/.test(value) ? value : "?";
}

function utf8Bytes(text: string): number {
  return new TextEncoder().encode(text).byteLength;
}
