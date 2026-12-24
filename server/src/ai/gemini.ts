import type { Question } from "./prompts.ts";

const BASE_URL = "https://generativelanguage.googleapis.com/v1beta/models";

// Thrown when a call fails. It holds only the status, never the user's code.
export class GeminiError extends Error {
  status: number; // HTTP status; 0 means a timeout or no connection

  constructor(status: number) {
    super(`Gemini call failed with status ${status}`);
    this.status = status;
  }
}

interface GeminiReply {
  candidates?: { content?: { parts?: { text?: string; thought?: boolean }[] } }[];
}

// Sends one question to one model and returns the text of its answer.
// Gives up after timeoutMs, because the free models are sometimes very slow.
export async function askGemini(
  question: Question,
  model: string,
  apiKey: string,
  timeoutMs: number,
): Promise<string> {
  let reply: GeminiReply;
  try {
    const res = await fetch(`${BASE_URL}/${model}:generateContent`, {
      method: "POST",
      headers: { "Content-Type": "application/json", "x-goog-api-key": apiKey },
      body: JSON.stringify({
        contents: [{ role: "user", parts: [{ text: question.prompt }] }],
        generationConfig: {
          responseMimeType: "application/json",
          responseJsonSchema: question.schema,
        },
      }),
      signal: AbortSignal.timeout(timeoutMs),
    });
    if (!res.ok) {
      throw new GeminiError(res.status);
    }
    reply = await res.json();
  } catch (err) {
    throw err instanceof GeminiError ? err : new GeminiError(0);
  }

  // Gemma also sends its thinking (thought: true). Keep only the real answer.
  const parts = reply.candidates?.[0]?.content?.parts ?? [];
  return parts
    .filter((part) => !part.thought)
    .map((part) => part.text ?? "")
    .join("");
}
