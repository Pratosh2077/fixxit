# Security

## Reporting a problem

If you find a security problem in Fixit, please report it **privately**: open this repository's
**Security** tab and click **Report a vulnerability**. Only the maintainers can see the report.

Please do not report security problems in public Issues, pull requests or discussions.

It helps if you include what you found, how to reproduce it, and what someone could do with it.

## How Fixit handles your data

- Fixit's server never stores your code. It passes your code to the AI and forgets it. It
  stores only small rate-limit counters, and its logs never contain your code.
- The AI provider's API keys are kept only as Cloudflare secrets. They are never in the code or in
  this repository.

See [Privacy in the README](README.md#privacy) for what Fixit sends and where.
