---
name: test-behaviour
description: Pick the test shape that proves a behaviour in cloud/. Use when you ask "how do I test this?", add a test for the Worker, the uploader or the stack, or review a test that might be tautological.
---

# Test a behaviour

A test proves one behaviour. Name that behaviour before you write the test, then pick the shape below that fits it.

Each shape checks against a fixed, independent answer. A test that reruns the code under test to get its expected
value cannot catch that code's mistakes.

## 1. A rule over many inputs: a table or a property

A rule that holds for many inputs is a table (`it.each`) or a property (`it.effect.prop` over Schema arbitraries). The
expected value is written out, never computed by the code under test. `apps/site/test/negotiate.test.ts` checks
Range headers against byte offsets written by hand:

```ts
["bytes=-100", { kind: "serve", offset: 900, length: 100 }],
["bytes=1000-", { kind: "refuse" }],
```

## 2. Behaviour over HTTP: the real Worker in workerd

The Worker is tested as a browser sees it: bundled with rolldown and run in miniflare (the same workerd and R2 as
local Cloudflare), through `LocalSite.layer` in `apps/site/scripts/local-site.ts`. Assert on what a client receives:
status, headers, bytes. Do not fake R2: its ranges, conditions and metadata are what is being tested.

The checks a deployed site must pass are in `apps/site/test/smoke-checks.ts`, and the same functions run against
miniflare (`site.test.ts`) and against the deployed site (`smoke.test.ts`, by hand after a deploy).

## 3. A seam: one example with a Layer

An example test fits one interface between parts, such as the uploader over a bucket. Supply the service through a
Layer: `putTree` is tested with `localStore` (a `Store` over miniflare's R2), the same interface the Cloudflare API
implements in `apps/site/scripts/store.ts`.

## 4. Anything with history: a model

Sequences (put, put again, a file changed between) depend on earlier steps. Generate command sequences and check the
real system against a small model after each step. **No model test yet** in cloud/; the candidate is `putTree` over
generated trees and republishes.

## 5. Always: plant a bug

1. Break the behaviour the test protects (for example, drop `Cross-Origin-Embedder-Policy` from `respond.ts`).
2. Run the test. It must fail.
3. Restore the code. The test must pass.

Reject these tests:

- A tautological test computes its expected answer with the code under test.
- A change-detector test fails on any edit and proves no rule.
- A regression test for a bug the suite already covers adds nothing.

Do not rewrite an expected result to match broken code.
