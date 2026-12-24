import type { Question } from "./prompts.ts";

const URL = "https://api.groq.com/openai/v1/chat/completions";
// The free plan allows 8,000 tokens a minute per model, so one answer must not
// use them all. A longer answer is cut off, and then we ask the next model.
const MAX_ANSWER_TOKENS = 2_500;

// Thrown when a call fails. It holds only the status, never the user's code.
export class GroqError extends Error {
  status: number; // HTTP status; 429 means the free limit is used up; 0 means a timeout

  constructor(status: number) {
    super(`Groq call failed with status ${status}`);
    this.status = status;
  }
}

interface GroqReply {
  choices?: { message?: { content?: string | null } }[];
}

// Sends one question to one Groq model and returns the text of its answer.
export async function askGroq(
  question: Question,
  model: string,
  apiKey: string,
  timeoutMs: number,
): Promise<string> {
  let reply: GroqReply;
  try {
    const res = await fetch(URL, {
      method: "POST",
      headers: { "Content-Type": "application/json", Authorization: `Bearer ${apiKey}` },
      body: JSON.stringify({
        model,
        messages: [{ role: "user", content: question.prompt }],
        // Little or no thinking, so the answer comes quickly.
        reasoning_effort: model.startsWith("qwen/") ? "none" : "low",
        max_completion_tokens: MAX_ANSWER_TOKENS,
        response_format: {
          type: "json_schema",
          json_schema: {
            name: "answer",
            strict: true,
            schema: { ...question.schema, additionalProperties: false },
          },
        },
      }),
      signal: AbortSignal.timeout(timeoutMs),
    });
    if (!res.ok) {
      throw new GroqError(res.status);
    }
    reply = await res.json();
  } catch (err) {
    throw err instanceof GroqError ? err : new GroqError(0);
  }
  return reply.choices?.[0]?.message?.content ?? "";
}
