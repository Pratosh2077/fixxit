// Test helpers (not a test file itself: its name does not end in .test.ts).
import { DatabaseSync } from "node:sqlite";
import { RateLimiter, type DurableObjectNamespace } from "../src/ratelimit.ts";

// A stand-in for Cloudflare's Durable Object storage: real SQLite, in memory.
function fakeStorage() {
  const db = new DatabaseSync(":memory:");
  let alarm: number | null = null;
  return {
    sql: {
      exec(query: string, ...bindings: (string | number | null)[]) {
        const rows = db.prepare(query).all(...bindings) as Record<string, unknown>[];
        return { toArray: () => rows };
      },
    },
    async getAlarm() {
      return alarm;
    },
    async setAlarm(time: number) {
      alarm = time;
    },
    db, // lets tests look inside
  };
}

// A stand-in for env.RATE_LIMITER: one real RateLimiter per IP, like Cloudflare.
export function fakeLimiterNamespace() {
  const objects = new Map<string, { limiter: RateLimiter; storage: ReturnType<typeof fakeStorage> }>();
  const namespace: DurableObjectNamespace = {
    idFromName: (name) => name,
    get(id) {
      const name = id as string;
      if (!objects.has(name)) {
        const storage = fakeStorage();
        objects.set(name, { limiter: new RateLimiter({ storage }, {}), storage });
      }
      const { limiter } = objects.get(name)!;
      return { fetch: (url, init) => limiter.fetch(new Request(url, init)) };
    },
  };
  return { namespace, objects };
}

// The env a test server needs.
// The limits below are test values on purpose. They don't need to match
// wrangler.jsonc: the real limits are settings there, and the tests are written
// for these numbers.
export function testEnv(extra: Record<string, unknown> = {}) {
  return {
    RATE_LIMITER: fakeLimiterNamespace().namespace,
    RATE_LIMIT_PER_MINUTE: 10,
    RATE_LIMIT_PER_DAY: 100,
    GROQ_ANSWERS_PER_DAY: 15,
    ...extra,
  };
}
