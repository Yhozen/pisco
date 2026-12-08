# anti-slop, vendored

Source: [dmmulroy/anti-slop](https://github.com/dmmulroy/anti-slop), `src/` at
`63dbb09f73438e550a6991dc6d778f979ffbf183` (2026-11-20), copied by hand on 2026-12-04, unchanged (excluded from `vp fmt`, so that it stays byte for byte upstream's: a
formatter's rewrite of it, in #116, was undone). MIT licence,
copyright (c) 2026 Dillon Mulroy: `LICENSE` here is upstream's. `vendor/eslint-stylistic/` is upstream's own vendored
copy of ESLint Stylistic, with its licence and `UPSTREAM.md`. There is no npm package: upstream asks to be vendored.

Upstream pins `@oxlint/plugins` and `oxlint` 1.78.0; here both are 1.96.0, exactly (cloud/package.json), the oxlint
that Vite+ 1.9.0 runs; `oxlint` itself is a dependency only for the rule tests' `oxlint/plugins-dev`. The 24 rule
tests upstream ships pass at that version: `pnpm test:rules` (run by `cloud.yml`).

## How it is used (`lint` in cloud/vite.config.ts)

`@cloudflare/oxlint-config` comes first, as upstream's README asks, and anti-slop only adds. Both plugins are
registered (`anti-slop`, `anti-slop-effect`), every rule on is an error.

**On:** the five Effect rules (`no-manual-effect-error-tag`, `no-manual-tag-comparison`,
`no-manual-tagged-construction`, `no-service-constructor-imports`, `prefer-effect-match`), and the generic rules the
Cloudflare preset does not have: `no-module-mocking`, `no-runtime-typeof`, `no-shape-in-symbol-names`,
`no-unknown-parameters`, `require-readable-spacing`, `require-safety-comment-for-type-assertion`; also
`oxc/no-accumulating-spread`, which upstream turns on beside them (the preset sets it to `deny` already).

**Off here, because the Cloudflare preset already has them** (through `@nkzw/oxlint-config`'s `quality` plugin, the
same rules under `quality/…`; turning on anti-slop's copy too reports every finding twice): `no-array-filter-map`,
`no-chained-type-assertions`, `no-conditional-empty-object-spread`, `no-known-value-widening`,
`no-object-parameters`, `no-reduce-accumulator-copy`, `no-reflect-apply`, `no-reflect-get`, `no-unknown-returns`,
`no-unknown-type-aliases`, `no-unsafe-dictionary-type`, `no-widen-then-assert`.

**Off because it fights the preset or Effect's guide:** none. Checked against `node_modules/effect/AGENTS.md`:
`no-runtime-typeof` agrees with its rule to use `Predicate` rather than hand-written guards;
`require-safety-comment-for-type-assertion` works beside the preset's `typescript/no-unsafe-type-assertion`;
`require-readable-spacing` adds blank lines oxfmt keeps.

## Updating

Diff upstream's `src/` between the commit above and the new one, port what applies, run `pnpm test:rules` and
`pnpm lint`, and update this file. Do not copy the folder over: record any local change here first.
