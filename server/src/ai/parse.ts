// What we need from the AI. `provider` is added later by getFix().
export interface AIAnswer {
  explanation: string;
  fix: string;
  corrected_code: string;
}

// Checks a reply in "fix" mode. Returns null if it is not usable.
export function parseFix(text: string, source: string): AIAnswer | null {
  const { explanation, fix, corrected_code } = parseObject(text);
  if (!isText(explanation) || !isText(fix) || !isText(corrected_code)) {
    return null; // a field is missing, empty or not text
  }

  const code = removeOldLines(removeFences(corrected_code), source);
  // We need the whole program, not only the changed lines.
  if (code === "" || (hasMain(source) && !hasMain(code))) {
    return null;
  }
  return { explanation: explanation.trim(), fix: fix.trim(), corrected_code: code + "\n" };
}

// Checks a reply in "hint" mode. The hint goes in `fix`, and the other two stay empty.
export function parseHint(text: string): AIAnswer | null {
  const { hint } = parseObject(text);
  if (!isText(hint) || hint.includes("```")) {
    return null; // missing, empty, or it has a block of code, which gives the answer away
  }
  return { explanation: "", fix: hint.trim(), corrected_code: "" };
}

// Returns the fields of a JSON object, or no fields if the text is anything else.
function parseObject(text: string): Record<string, unknown> {
  try {
    const data: unknown = JSON.parse(removeFences(text));
    return typeof data === "object" && data !== null ? (data as Record<string, unknown>) : {};
  } catch {
    return {}; // not valid JSON
  }
}

function isText(value: unknown): value is string {
  return typeof value === "string" && value.trim() !== "";
}

// The AI sometimes keeps a line it removed as a comment, e.g. "// free(p); // removed".
// We delete such a comment if it holds a line of the user's program.
function removeOldLines(code: string, source: string): string {
  const oldLines = new Set(source.split("\n").map((line) => line.trim()));
  const isOldLine = (line: string) => {
    const comment = line.trim();
    const match = comment.match(/^\/\/\s*(.*?[;{}])\s*(\/\/.*)?$/);
    return match !== null && oldLines.has(match[1]) && !oldLines.has(comment);
  };
  return code
    .split("\n")
    .filter((line) => !isOldLine(line))
    .join("\n");
}

function hasMain(code: string): boolean {
  return /\bmain\s*\(/.test(code);
}

// Removes ``` marks around the text, if the AI added them anyway.
function removeFences(text: string): string {
  const match = text.trim().match(/^```[^\n]*\n([\s\S]*?)\n?```$/);
  return (match ? match[1] : text).trim();
}
