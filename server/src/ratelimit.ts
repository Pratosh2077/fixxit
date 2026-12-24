// Per-IP rate limits for POST /v1/fix (429 Too Many Requests).
//
// Two parts:
// 1. RateLimiter: a Durable Object. Cloudflare runs one copy of it per IP address, and
//    each copy keeps its own small SQLite table of counters. Only counters are stored,
//    never code or request bodies.
// 2. rateLimiterFor(): what the route calls. It sends small JSON messages to the
//    RateLimiter for one IP and gets back "allowed" or "wait N seconds".
//
// The limits are settings ("vars") in wrangler.jsonc, not numbers in this file.

const MINUTE = 60;      // seconds
const DAY = 24 * 60 * 60;

// Which limit was hit. The route uses it to pick the message.
export type LimitName = "minute" | "day" | "groq";

export interface LimitResult {
  allowed: boolean;
  retryAfter: number;   // seconds until the limit resets; 0 when allowed
  limit?: LimitName;    // set when not allowed
}

interface Limits {
  perMinute: number;
  perDay: number;
  groqPerDay: number;
}

// What the RateLimiter is asked to do.
type Action = "request" | "groq-check" | "groq-count";

// ---------- Cloudflare types (only the parts we use) ----------
// We describe them here instead of adding the @cloudflare/workers-types library.

interface SqlStorage {
  exec(query: string, ...bindings: (string | number | null)[]): { toArray(): Record<string, unknown>[] };
}

interface DurableObjectStorage {
  sql: SqlStorage;
  getAlarm(): Promise<number | null>;
  setAlarm(time: number): Promise<void>;
}

export interface DurableObjectState {
  storage: DurableObjectStorage;
}

export interface DurableObjectNamespace {
  idFromName(name: string): unknown;
  get(id: unknown): { fetch(url: string, init?: RequestInit): Promise<Response> };
}

// The settings and binding from wrangler.jsonc that rate limiting needs.
export interface RateLimitEnv {
  RATE_LIMITER: DurableObjectNamespace;
  RATE_LIMIT_PER_MINUTE: number | string;
  RATE_LIMIT_PER_DAY: number | string;
  GROQ_ANSWERS_PER_DAY: number | string;
}

// ---------- 1. The Durable Object (one per IP) ----------

// Counters use fixed windows: a minute window starts at :00 seconds, and a day window
// starts at 00:00 UTC. Every window's row is deleted once its window has ended.
export class RateLimiter {
  private storage: DurableObjectStorage;
  private sql: SqlStorage;

  constructor(state: DurableObjectState, _env: unknown) {
    this.storage = state.storage;
    this.sql = state.storage.sql;
    // name: "minute", "day" or "groq". expires_at: when the window ends (seconds).
    this.sql.exec(`CREATE TABLE IF NOT EXISTS counters (
      name TEXT PRIMARY KEY,
      count INTEGER NOT NULL,
      expires_at INTEGER NOT NULL
    )`);
  }

  // The Worker sends: { action, limits }. We answer with a LimitResult.
  async fetch(request: Request): Promise<Response> {
    const { action, limits } = (await request.json()) as { action: Action; limits: Limits };
    const now = nowSeconds();
    this.deleteExpired(now);

    let result: LimitResult;
    if (action === "request") {
      result = this.takeRequest(limits, now);
    } else if (action === "groq-check") {
      result = this.check("groq", limits.groqPerDay, DAY, now);
    } else {
      this.add("groq", DAY, now);
      result = { allowed: true, retryAfter: 0 };
    }

    await this.scheduleCleanup();
    return Response.json(result);
  }

  // Cloudflare calls this at the time given to setAlarm(), even if no requests come.
  // It removes the counters of an IP that stopped sending requests.
  async alarm(): Promise<void> {
    this.deleteExpired(nowSeconds());
    await this.scheduleCleanup();
  }

  // One request uses one place in both the minute and the day limit.
  // A request that is turned away is not counted.
  private takeRequest(limits: Limits, now: number): LimitResult {
    const minute = this.check("minute", limits.perMinute, MINUTE, now);
    if (!minute.allowed) return minute;
    const day = this.check("day", limits.perDay, DAY, now);
    if (!day.allowed) return day;

    this.add("minute", MINUTE, now);
    this.add("day", DAY, now);
    return { allowed: true, retryAfter: 0 };
  }

  // Is there room for one more? Does not count anything.
  private check(name: LimitName, limit: number, window: number, now: number): LimitResult {
    const rows = this.sql.exec("SELECT count FROM counters WHERE name = ?", name).toArray();
    const count = rows.length > 0 ? Number(rows[0].count) : 0;
    if (count < limit) return { allowed: true, retryAfter: 0 };
    return { allowed: false, retryAfter: windowEnd(window, now) - now, limit: name };
  }

  // Adds one. A new window starts at 1 (old rows were already deleted).
  private add(name: LimitName, window: number, now: number): void {
    this.sql.exec(
      `INSERT INTO counters (name, count, expires_at) VALUES (?, 1, ?)
       ON CONFLICT(name) DO UPDATE SET count = count + 1`,
      name,
      windowEnd(window, now),
    );
  }

  private deleteExpired(now: number): void {
    this.sql.exec("DELETE FROM counters WHERE expires_at <= ?", now);
  }

  // Wake up when the next counter ends, so old counters never stay behind.
  private async scheduleCleanup(): Promise<void> {
    const rows = this.sql.exec("SELECT MIN(expires_at) AS next FROM counters").toArray();
    const next = rows[0]?.next;
    if (next === null || next === undefined) return; // nothing stored
    if ((await this.storage.getAlarm()) === null) {
      await this.storage.setAlarm(Number(next) * 1000);
    }
  }
}

// When the current window ends, in seconds. E.g. for a minute window at 10:00:42,
// the window started at 10:00:00 and ends at 10:01:00.
function windowEnd(window: number, now: number): number {
  return Math.floor(now / window) * window + window;
}

function nowSeconds(): number {
  return Math.floor(Date.now() / 1000);
}

// ---------- Which addresses count as one user ----------

// IPv4: the address itself, e.g. "1.2.3.4".
// IPv6: its first 4 groups (its /64 network), e.g. "2001:db8:0:1::/64". One home or
// hostel network usually gets a whole /64, and each device can pick new addresses
// inside it, so counting single IPv6 addresses would let one user act like many.
// Anything we can't read is counted as itself.
export function rateLimitKey(ip: string): string {
  if (!ip.includes(":")) return ip; // IPv4 (or "unknown")

  // An IPv4 address written as IPv6, e.g. "::ffff:1.2.3.4": count it as IPv4.
  const mapped = /^::ffff:(\d{1,3}(\.\d{1,3}){3})$/i.exec(ip);
  if (mapped) return mapped[1];

  const groups = expandIPv6(ip);
  return groups ? `${groups.slice(0, 4).join(":")}::/64` : ip;
}

// "2001:db8::1" -> ["2001", "db8", "0", "0", "0", "0", "0", "1"], or null if invalid.
// "::" stands for one or more groups of zeros, and may appear only once.
function expandIPv6(ip: string): string[] | null {
  const halves = ip.toLowerCase().split("::");
  if (halves.length > 2) return null;

  const head = halves[0] === "" ? [] : halves[0].split(":");
  const tail = halves.length === 1 || halves[1] === "" ? [] : halves[1].split(":");
  const missing = 8 - head.length - tail.length;
  if (halves.length === 1 ? missing !== 0 : missing < 1) return null;

  const groups = [...head, ...Array(missing).fill("0"), ...tail];
  if (!groups.every((g) => /^[0-9a-f]{1,4}$/.test(g))) return null;
  // Same spelling for the same number: "0db8" and "db8" are one group.
  return groups.map((g) => parseInt(g, 16).toString(16));
}

// ---------- 2. What the route calls ----------

export interface IpLimiter {
  takeRequest(): Promise<LimitResult>; // counts this request; 429 if over a limit
  checkGroq(): Promise<LimitResult>;   // may this IP still get a Groq answer today?
  countGroq(): Promise<void>;          // call after a successful answer from Groq
}

export function rateLimiterFor(env: RateLimitEnv, ip: string): IpLimiter {
  const limits = readLimits(env);
  const stub = env.RATE_LIMITER.get(env.RATE_LIMITER.idFromName(rateLimitKey(ip)));

  async function send(action: Action): Promise<LimitResult> {
    // The URL is not used: the message goes straight to this IP's RateLimiter.
    const res = await stub.fetch("https://rate-limiter/", {
      method: "POST",
      body: JSON.stringify({ action, limits }),
    });
    return (await res.json()) as LimitResult;
  }

  return {
    takeRequest: () => send("request"),
    checkGroq: () => send("groq-check"),
    countGroq: async () => {
      await send("groq-count");
    },
  };
}

// Reads the three limits from wrangler.jsonc. A missing or wrong setting is our
// mistake, so it throws, and the route answers 500.
function readLimits(env: RateLimitEnv): Limits {
  return {
    perMinute: readLimit(env.RATE_LIMIT_PER_MINUTE, "RATE_LIMIT_PER_MINUTE"),
    perDay: readLimit(env.RATE_LIMIT_PER_DAY, "RATE_LIMIT_PER_DAY"),
    groqPerDay: readLimit(env.GROQ_ANSWERS_PER_DAY, "GROQ_ANSWERS_PER_DAY"),
  };
}

function readLimit(value: unknown, name: string): number {
  const limit = Number(value);
  if (value === undefined || value === "" || !Number.isInteger(limit) || limit < 0) {
    throw new Error(`${name} must be a whole number in wrangler.jsonc`);
  }
  return limit;
}

// The message for each limit. Retry-After gives the exact number of seconds.
export function limitMessage(env: RateLimitEnv, result: LimitResult): string {
  switch (result.limit) {
    case "minute":
      return `Too many requests: the limit is ${env.RATE_LIMIT_PER_MINUTE} a minute. ` +
        `Try again in ${result.retryAfter} seconds.`;
    case "day":
      return `Daily limit reached: the limit is ${env.RATE_LIMIT_PER_DAY} requests a day. ` +
        "It resets at 00:00 UTC.";
    default:
      return `Daily AI limit reached: you have used today's ${env.GROQ_ANSWERS_PER_DAY} fast ` +
        "answers, and no other AI is available right now. It resets at 00:00 UTC.";
  }
}
