import assert from "node:assert/strict";
import { test } from "node:test";
import app from "../src/index.ts";

test("GET /health returns status ok", async () => {
  const res = await app.request("/health");

  assert.equal(res.status, 200);
  assert.deepEqual(await res.json(), { status: "ok" });
});
