import { Hono, type Context } from "hono";
import { AIUnavailableError, getFix, type Env } from "./ai/index.ts";
import {
  limitMessage,
  rateLimiterFor,
  type LimitResult,
  type RateLimitEnv,
} from "./ratelimit.ts";
import { logFix, type FixLogInfo } from "./log.ts";
import type { ErrorResponse } from "./types.ts";
import { readFixRequest } from "./validate.ts";

// Cloudflare needs the Durable Object class to be exported from the main file.
export { RateLimiter } from "./ratelimit.ts";

// Everything in c.env: the AI layer's keys and settings, and the rate limit ones.
type Bindings = Env & RateLimitEnv;

// Builds the server. `fix` is the function that asks the AI for an answer.
// The real server uses getFix() from ai/index.ts; tests pass in a fake one.
export function createApp(fix: typeof getFix = getFix) {
  // Bindings tells Hono what c.env holds (secrets, settings and the rate limiter).
  const app = new Hono<{ Bindings: Bindings }>();

  // Lets us check that the server is running. Never rate limited.
  app.get("/health", (c) => c.json({ status: "ok" }));

  // Handles the request, then writes one safe log line (see log.ts).
  app.post("/v1/fix", async (c) => {
    const started = Date.now();
    const ip = c.req.header("CF-Connecting-IP");
    const info: FixLogInfo = {};

    const res = await handleFix(c, fix, ip ?? "unknown", info);

    logFix(res.status, info, Date.now() - started);
    return res;
  });

  return app;
}

// The steps of POST /v1/fix. Fills in `info` for the log line as it goes.
async function handleFix(
  c: Context<{ Bindings: Bindings }>,
  fix: typeof getFix,
  ip: string,
  info: FixLogInfo,
): Promise<Response> {
  try {
    // 1. Rate limits (429), before reading the body.
    const limiter = rateLimiterFor(c.env, ip);
    const allowed = await limiter.takeRequest();
    if (!allowed.allowed) return tooManyRequests(c, allowed);

    // 2. Size, JSON and every field (400/413).
    const checked = await readFixRequest(c.req.raw);
    if (!checked.ok) {
      const error: ErrorResponse = { error: checked.error };
      return c.json(error, checked.status);
    }
    info.request = checked.request;

    // 3. Has this IP used today's Groq answers? Then only Gemma may answer.
    const groq = await limiter.checkGroq();
    if (!groq.allowed && !c.env.GEMINI_API_KEY) return tooManyRequests(c, groq);

    // 4. Ask the AI. Count the answer only if Groq gave it.
    const answer = await fix(checked.request, c.env, { allowGroq: groq.allowed });
    info.provider = answer.provider;
    if (answer.provider === "groq") await limiter.countGroq();
    return c.json(answer);
  } catch (err) {
    if (err instanceof AIUnavailableError) {
      const error: ErrorResponse = { error: "AI is busy right now, please try again later" };
      return c.json(error, 503);
    }
    // Anything else is a bug on our side. Never send its details to the user.
    // The log line gets only the error's name.
    info.error = err;
    const error: ErrorResponse = { error: "Something went wrong on the server" };
    return c.json(error, 500);
  }
}

// 429 with a clear message and Retry-After (seconds to wait).
function tooManyRequests(c: Context<{ Bindings: Bindings }>, result: LimitResult) {
  c.header("Retry-After", String(result.retryAfter));
  const error: ErrorResponse = { error: limitMessage(c.env, result) };
  return c.json(error, 429);
}

export default createApp();
