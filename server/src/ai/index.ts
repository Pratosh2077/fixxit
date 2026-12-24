import type { FixRequest, FixResponse } from "../types.ts";
import { askGemini, GeminiError } from "./gemini.ts";
import { askGroq, GroqError } from "./groq.ts";
import { type AIAnswer, parseFix, parseHint } from "./parse.ts";
import { buildFixQuestion, buildHintQuestion, buildRetryQuestion, type Question } from "./prompts.ts";

// Settings and secrets the AI layer needs. Real keys never go in the code:
// they live in .dev.vars (your computer) or Cloudflare secrets (live server).
export interface Env {
  GROQ_API_KEY?: string;
  GROQ_MODELS?: string;         // optional: Groq models, e.g. "model-a,model-b"; asked in this order
  GEMINI_API_KEY?: string;
  GEMINI_MODEL?: string;        // optional: the first Gemma model to ask
  GEMINI_BACKUP_MODEL?: string; // optional: the last model to ask
  ALLOW_MOCK?: string;          // "true" gives a fake answer without a key; only for local tests
}

export interface FixOptions {
  // false when this user has used up today's share of Groq. Then only Gemma is asked.
  allowGroq?: boolean;
}

export type FixResult = FixResponse;

// Thrown when every AI provider fails. The route turns it into a 503.
export class AIUnavailableError extends Error {}

const DEFAULT_GROQ_MODELS = "openai/gpt-oss-120b,openai/gpt-oss-20b,qwen/qwen3.8-27b";

// One AI model to ask, and how to ask it.
interface Step {
  provider: "groq" | "gemini";
  ask: (question: Question) => Promise<string>;
}

// Asks the AI why the program crashed and how to fix it, only for a hint, or for a
// better fix because the last one failed.
// Each model gets one try. If it is busy, slow, out of free requests or gives a bad
// reply, we go to the next one.
export async function getFix(
  req: FixRequest,
  env: Env,
  options: FixOptions = {},
): Promise<FixResult> {
  // Never on the live server: fixit would replace the user's program with the fake one.
  if (!env.GROQ_API_KEY && !env.GEMINI_API_KEY && env.ALLOW_MOCK === "true") {
    return fakeAnswer();
  }

  const question = buildQuestion(req);
  for (const step of listSteps(env, options.allowGroq ?? true)) {
    try {
      const reply = await step.ask(question);
      const answer = parseReply(reply, req);
      if (answer) {
        return { ...answer, provider: step.provider };
      }
    } catch (err) {
      if (!(err instanceof GroqError || err instanceof GeminiError)) {
        throw err; // a bug in our code, not a problem at Groq or Google
      }
    }
  }
  throw new AIUnavailableError("every AI model failed, or no key is set");
}

function buildQuestion(req: FixRequest): Question {
  switch (req.mode) {
    case "hint":
      return buildHintQuestion(req);
    case "retry":
      return buildRetryQuestion(req);
    default:
      return buildFixQuestion(req);
  }
}

// Returns null if the reply is not usable, so the next model is asked.
function parseReply(reply: string, req: FixRequest): AIAnswer | null {
  if (req.mode === "hint") {
    return parseHint(reply);
  }
  const answer = parseFix(reply, req.source);
  // The same code would only fail again.
  if (req.mode === "retry" && answer?.corrected_code.trim() === req.previous_code.trim()) {
    return null;
  }
  return answer;
}

// The models to ask, in order. Groq is fast but has few free requests. Gemma is slow
// and often busy, so it is the backup.
// Slowest case: 3 x 10 + 20 + 60 = 110 seconds. The client waits 120 seconds.
function listSteps(env: Env, allowGroq: boolean): Step[] {
  const steps: Step[] = [];

  const groqKey = env.GROQ_API_KEY;
  if (groqKey && allowGroq) {
    for (const model of (env.GROQ_MODELS || DEFAULT_GROQ_MODELS).split(",")) {
      steps.push({ provider: "groq", ask: (q) => askGroq(q, model.trim(), groqKey, 10_000) });
    }
  }

  const geminiKey = env.GEMINI_API_KEY;
  if (geminiKey) {
    const first = env.GEMINI_MODEL || "gemma-4-26b-a4b-it";
    const backup = env.GEMINI_BACKUP_MODEL || "gemma-4-31b-it";
    steps.push({ provider: "gemini", ask: (q) => askGemini(q, first, geminiKey, 20_000) });
    steps.push({ provider: "gemini", ask: (q) => askGemini(q, backup, geminiKey, 60_000) });
  }
  return steps;
}

// The sample answer for local tests without an API key.
function fakeAnswer(): FixResult {
  return {
    explanation: "Mock: your program dereferenced a NULL pointer.",
    fix: "Mock: check the pointer is not NULL before using it.",
    corrected_code: "int main(void) { return 0; }",
    provider: "mock",
  };
}
