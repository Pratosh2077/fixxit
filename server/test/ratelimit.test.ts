import assert from "node:assert/strict";
import { test } from "node:test";
import { createApp } from "../src/index.ts";
import type { FixOptions, FixResult } from "../src/ai/index.ts";
import { fakeLimiterNamespace, testEnv } from "./helpers.ts";
import { rateLimitKey } from "../src/ratelimit.ts";

// 2026-12-23 10:00:00 UTC: the start of a minute, far from midnight.
const START = Date.UTC(2026, 11, 23, 10, 0, 0);
const SECOND = 1000;
const MINUTE = 60 * SECOND;

const goodBody = JSON.stringify({
  language: "c",
  source: "int main(void) { int *p = 0; *p = 42; }",
  crash_report: {
    signal: "SIGSEGV",
    raw_signal: 11,
    description: "Segmentation fault",
    debugger: "gdb",
    crash_frame: { function: "main", file: "a.c", line: 1 },
    frames: [{ function: "main", file: "a.c", line: 1 }],
    warnings: [],
  },
  compiler_output: "",
  mode: "fix",
  platform: "linux",
  client_version: "0.1.0",
});

// A server whose fake AI answers as `provider` and records the options it got.
function makeServer(provider: string | (() => string) = "mock") {
  const calls: FixOptions[] = [];
  const server = createApp(async (_req, _env, options = {}) => {
    calls.push(options);
    const name = typeof provider === "function" ? provider() : provider;
    const answer: FixResult = { explanation: "e", fix: "f", corrected_code: "c", provider: name };
    return answer;
  });
  return { server, calls };
}

async function post(server: ReturnType<typeof createApp>, env: object, ip: string, body = goodBody) {
  const res = await server.request(
    "/v1/fix",
    {
      method: "POST",
      headers: { "Content-Type": "application/json", "CF-Connecting-IP": ip },
      body,
    },
    env,
  );
  return {
    status: res.status,
    retryAfter: res.headers.get("Retry-After"),
    json: (await res.json()) as any,
  };
}

// Sends `count` requests, moving the clock one minute after every 10 so the
// minute limit is never hit. Returns the statuses.
async function postMany(
  t: any,
  server: ReturnType<typeof createApp>,
  env: object,
  ip: string,
  count: number,
): Promise<number[]> {
  const statuses: number[] = [];
  for (let i = 0; i < count; i++) {
    if (i > 0 && i % 10 === 0) t.mock.timers.tick(MINUTE);
    statuses.push((await post(server, env, ip)).status);
  }
  return statuses;
}

test("request 11 in one minute gets 429 with Retry-After", async (t) => {
  t.mock.timers.enable({ apis: ["Date"], now: START });
  const { server } = makeServer();
  const env = testEnv();

  for (let i = 1; i <= 10; i++) {
    assert.equal((await post(server, env, "1.1.1.1")).status, 200, `request ${i}`);
  }
  t.mock.timers.tick(15 * SECOND);
  const res = await post(server, env, "1.1.1.1");

  assert.equal(res.status, 429);
  assert.equal(res.retryAfter, "45"); // the minute ends at 10:01:00
  assert.deepEqual(res.json, {
    error: "Too many requests: the limit is 10 a minute. Try again in 45 seconds.",
  });
});

test("it works again after the minute is over", async (t) => {
  t.mock.timers.enable({ apis: ["Date"], now: START });
  const { server } = makeServer();
  const env = testEnv();

  for (let i = 0; i < 10; i++) await post(server, env, "1.1.1.1");
  assert.equal((await post(server, env, "1.1.1.1")).status, 429);

  t.mock.timers.tick(MINUTE);
  assert.equal((await post(server, env, "1.1.1.1")).status, 200);
});

test("two IPs do not affect each other", async (t) => {
  t.mock.timers.enable({ apis: ["Date"], now: START });
  const { server } = makeServer();
  const env = testEnv();

  for (let i = 0; i < 10; i++) await post(server, env, "1.1.1.1");
  assert.equal((await post(server, env, "1.1.1.1")).status, 429);
  assert.equal((await post(server, env, "2.2.2.2")).status, 200);
});

test("the daily limit: request 101 in a day gets 429 until 00:00 UTC", async (t) => {
  t.mock.timers.enable({ apis: ["Date"], now: START });
  const { server } = makeServer();
  const env = testEnv();

  const statuses = await postMany(t, server, env, "1.1.1.1", 100);
  assert.ok(statuses.every((s) => s === 200));

  t.mock.timers.tick(MINUTE); // a fresh minute, so only the day limit can stop it
  const res = await post(server, env, "1.1.1.1");
  assert.equal(res.status, 429);
  assert.match(res.json.error, /^Daily limit reached: the limit is 100 requests a day/);
  const midnight = Date.UTC(2026, 11, 24);
  assert.equal(res.retryAfter, String((midnight - Date.now()) / SECOND));

  t.mock.timers.setTime(midnight); // the next day
  assert.equal((await post(server, env, "1.1.1.1")).status, 200);
});

test("only answers from Groq count toward the Groq limit", async (t) => {
  t.mock.timers.enable({ apis: ["Date"], now: START });
  let provider = "gemini";
  const { server, calls } = makeServer(() => provider);
  const env = testEnv({ GEMINI_API_KEY: "test-key" });

  // 20 answers from Gemma do not use any of the 15 Groq answers.
  await postMany(t, server, env, "1.1.1.1", 20);
  assert.ok(calls.every((options) => options.allowGroq === true));

  // 15 answers from Groq use them all.
  t.mock.timers.tick(MINUTE);
  provider = "groq";
  await postMany(t, server, env, "1.1.1.1", 15);
  assert.ok(calls.every((options) => options.allowGroq === true));

  // The next request may only use Gemma, and still gets an answer.
  t.mock.timers.tick(MINUTE);
  provider = "gemini";
  const res = await post(server, env, "1.1.1.1");
  assert.equal(res.status, 200);
  assert.equal(calls.at(-1)?.allowGroq, false);

  // Another IP still has all its Groq answers.
  await post(server, env, "2.2.2.2");
  assert.equal(calls.at(-1)?.allowGroq, true);
});

test("Groq used up and no Gemini key: 429, and the AI is not asked", async (t) => {
  t.mock.timers.enable({ apis: ["Date"], now: START });
  const { server, calls } = makeServer("groq");
  const env = testEnv(); // no GEMINI_API_KEY

  await postMany(t, server, env, "1.1.1.1", 15);
  t.mock.timers.tick(MINUTE);
  const before = calls.length;
  const res = await post(server, env, "1.1.1.1");

  assert.equal(res.status, 429);
  assert.match(res.json.error, /^Daily AI limit reached: you have used today's 15 fast answers/);
  assert.equal(res.retryAfter, String((Date.UTC(2026, 11, 24) - Date.now()) / SECOND));
  assert.equal(calls.length, before);
});

test("limits are checked before validation, so bad requests count too", async (t) => {
  t.mock.timers.enable({ apis: ["Date"], now: START });
  const { server, calls } = makeServer();
  const env = testEnv();

  for (let i = 0; i < 10; i++) {
    assert.equal((await post(server, env, "1.1.1.1", "{not json")).status, 400);
  }
  assert.equal((await post(server, env, "1.1.1.1", "{not json")).status, 429);
  assert.equal(calls.length, 0);
});

test("/health is never rate limited", async (t) => {
  t.mock.timers.enable({ apis: ["Date"], now: START });
  const { server } = makeServer();
  const env = testEnv();

  for (let i = 0; i < 10; i++) await post(server, env, "1.1.1.1");
  assert.equal((await post(server, env, "1.1.1.1")).status, 429);

  for (let i = 0; i < 200; i++) {
    const res = await server.request("/health", { headers: { "CF-Connecting-IP": "1.1.1.1" } }, env);
    assert.equal(res.status, 200);
  }
});

test("only counters are stored, and old ones are deleted", async (t) => {
  t.mock.timers.enable({ apis: ["Date"], now: START });
  const { server } = makeServer("groq");
  const { namespace, objects } = fakeLimiterNamespace();
  const env = testEnv({ RATE_LIMITER: namespace });

  await post(server, env, "1.1.1.1");
  const { limiter, storage } = objects.get("1.1.1.1")!;
  const rows = () => storage.db.prepare("SELECT * FROM counters ORDER BY name").all();

  // Three small rows: no code, no request body.
  assert.deepEqual(rows().map((r: any) => [r.name, r.count]), [["day", 1], ["groq", 1], ["minute", 1]]);
  assert.deepEqual(Object.keys(rows()[0]).sort(), ["count", "expires_at", "name"]);

  // A cleanup alarm is set for when the first counter ends (the minute).
  assert.equal(await storage.getAlarm(), START + MINUTE);

  // After the day is over, the alarm deletes every counter.
  t.mock.timers.setTime(Date.UTC(2026, 11, 24));
  await storage.setAlarm(null as any); // Cloudflare clears an alarm once it has run
  await limiter.alarm();
  assert.deepEqual(rows(), []);
});

test("a missing limit setting gives 500, not unlimited requests", async () => {
  const { server } = makeServer();
  const env = testEnv({ RATE_LIMIT_PER_MINUTE: undefined });
  const res = await post(server, env, "1.1.1.1");
  assert.equal(res.status, 500);
  assert.deepEqual(res.json, { error: "Something went wrong on the server" });
});

// ---------- IPv6: one /64 network counts as one user ----------

test("rateLimitKey: IPv4 stays as it is", () => {
  assert.equal(rateLimitKey("1.2.3.4"), "1.2.3.4");
  assert.equal(rateLimitKey("unknown"), "unknown");
});

test("rateLimitKey: IPv6 becomes its first 4 groups, after expanding ::", () => {
  const cases: [string, string][] = [
    // full address
    ["2001:0db8:85a3:0042:1000:8a2e:0370:7334", "2001:db8:85a3:42::/64"],
    // :: in the middle, the end, the start, and all of it
    ["2001:db8::1", "2001:db8:0:0::/64"],
    ["2001:db8:1:2::", "2001:db8:1:2::/64"],
    ["2001:db8:1::5:6:7:8", "2001:db8:1:0::/64"],
    ["::1", "0:0:0:0::/64"],
    ["::", "0:0:0:0::/64"],
    // :: standing for exactly one group
    ["2001:db8:1:2:3:4:5::", "2001:db8:1:2::/64"],
    ["2001:db8:1::4:5:6:7", "2001:db8:1:0::/64"],
    // capitals and leading zeros do not make a different user
    ["2001:DB8:00AB:0001::1", "2001:db8:ab:1::/64"],
  ];
  for (const [ip, key] of cases) assert.equal(rateLimitKey(ip), key, ip);
});

test("rateLimitKey: two devices on one network share a key, other networks do not", () => {
  const phone = rateLimitKey("2001:db8:aa:1:1111:2222:3333:4444");
  const laptop = rateLimitKey("2001:db8:aa:1::abcd");
  const neighbour = rateLimitKey("2001:db8:aa:2::abcd");
  assert.equal(phone, laptop);
  assert.notEqual(phone, neighbour);
});

test("rateLimitKey: an IPv4 address written as IPv6 counts as that IPv4 address", () => {
  assert.equal(rateLimitKey("::ffff:1.2.3.4"), "1.2.3.4");
  assert.equal(rateLimitKey("::FFFF:10.0.0.1"), "10.0.0.1");
});

test("rateLimitKey: an address we can't read is counted as itself", () => {
  for (const bad of ["2001:db8::1::2", "1:2:3:4:5:6:7", "1:2:3:4:5:6:7:8:9", "2001:db8::zzzz",
    "12345::1", "1:2:3:4:5:6:7:8::", ":1:2:3:4:5:6:7", "2001:db8::1.2.3.4"]) {
    assert.equal(rateLimitKey(bad), bad, bad);
  }
});

test("two IPv6 addresses in one /64 share the minute limit", async (t) => {
  t.mock.timers.enable({ apis: ["Date"], now: START });
  const { server } = makeServer();
  const env = testEnv();

  for (let i = 0; i < 10; i++) await post(server, env, `2001:db8:aa:1::${i + 1}`);
  assert.equal((await post(server, env, "2001:db8:aa:1:ffff:ffff:ffff:ffff")).status, 429);
  assert.equal((await post(server, env, "2001:db8:aa:2::1")).status, 200); // another network
});
