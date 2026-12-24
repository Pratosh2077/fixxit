# The AI layer

`getFix()` in `index.ts` sends a crash to an AI and returns an explanation and a fix, or a hint.

| File | What it does |
|---|---|
| `index.ts` | `getFix()`: asks the models one after another until one gives a usable answer |
| `prompts.ts` | The questions we send: fix, hint and retry |
| `groq.ts`, `gemini.ts` | Send one question to one model |
| `parse.ts` | Checks the reply before anyone uses it |

## Keys

Keys go only in `server/.dev.vars` (your computer) or in Cloudflare secrets (live server). Never put
one in code, chat or screenshots.

- The owner of a Groq key must be 18 or older. Turn on Zero Data Retention first:
  https://console.groq.com/settings/data-controls
- Set or replace the key on the live server: `npx wrangler secret put GROQ_API_KEY` in `server/`.
- **If a key leaks**, delete it on https://console.groq.com/keys first. Only that stops the person who
  has it. Then make a new key and replace the old one on the live server.
- Do not put a Gemini key on the live server. The main README says that code goes only to Groq.

Without a key, the server answers with status 503: "AI is busy right now, please try again later".

## Local tests without a key

Put `ALLOW_MOCK=true` in `server/.dev.vars` to get a fake answer. Never set it on the live server:
fixit would replace the user's program with the fake one.

## If users see "AI is busy right now"

The free Groq limit is probably used up: 100 requests a day for each model, about 300 in total for all
users. If it happens often, lower `GROQ_ANSWERS_PER_DAY` in `wrangler.jsonc` and deploy. It can also
mean that the key is missing, wrong or deleted.

## Changing the prompts

`FIX_RULES` in `prompts.ts` has the rules for fixes and retries. `buildHintQuestion()` is for hints.
Test every change on the real AI with `scripts/run_tests.sh --fixit`, because a small change in the
words can make other fixes worse. Also read the fixes: "ran without crashing" does not mean correct.

## Changing the models

Add `"GROQ_MODELS": "model-a,model-b"` to `vars` in `wrangler.jsonc` and deploy. They are asked in that
order. The default list is in `index.ts`. More models need more time: each one gets 10 seconds, and the
client waits 120 seconds in total.
