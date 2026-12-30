# anti-slop, vendored

Source: [dmmulroy/anti-slop](https://github.com/dmmulroy/anti-slop), `src/` at
`63dbb09f73438e550a6991dc6d778f979ffbf183` (2026-11-20, still upstream's newest on 2026-12-30), copied by hand on
2026-12-04. MIT licence, copyright (c) 2026 Dillon Mulroy: `LICENSE` here is upstream's. `vendor/eslint-stylistic/` is
upstream's own vendored copy of ESLint Stylistic, with its licence and `UPSTREAM.md`. There is no npm package: upstream
asks to be vendored.

Upstream's README says to prefer `@cloudflare/oxlint-config` and to use anti-slop only for what that does not cover.
So only those rules are here. On 2026-12-30 the 12 rules the preset carries were removed, with their tests and the five
files of `shared/` only they used. The files that stay are byte for byte upstream's (excluded from `vp fmt` for that),
except `index.ts`: the removed rules' lines are out of it.

Upstream pins `@oxlint/plugins` and `oxlint` 1.78.0; here both are 1.99.0, exactly (cloud/package.json), the oxlint
that Vite+ 1.12.0 runs; `oxlint` itself is a dependency only for the rule tests' `oxlint/plugins-dev`. The tests of the
rules here pass at that version: `pnpm test:rules` (run by `cloud.yml`).

## How it is used (`lint` in cloud/vite.config.ts)

The preset comes first and anti-slop only adds. Both plugins are registered (`anti-slop`, `anti-slop-effect`), and every
rule here is on, as an error:

- **Generic:** `no-module-mocking`, `no-runtime-typeof`, `no-shape-in-symbol-names`, `no-unknown-parameters`,
  `require-readable-spacing`, `require-safety-comment-for-type-assertion`.
- **Effect:** `no-manual-effect-error-tag`, `no-manual-tag-comparison`, `no-manual-tagged-construction`,
  `no-service-constructor-imports`, `prefer-effect-match`.

**From the preset** (through `@nkzw/oxlint-config`'s `quality` plugin, the same rules under `quality/…`):
`no-array-filter-map`, `no-chained-type-assertions`, `no-conditional-empty-object-spread`, `no-known-value-widening`,
`no-object-parameters`, `no-reduce-accumulator-copy`, `no-reflect-apply`, `no-reflect-get`, `no-unknown-returns`,
`no-unknown-type-aliases`, `no-unsafe-dictionary-type`, `no-widen-then-assert`; and `oxc/no-accumulating-spread`.
The preset turns `no-known-value-widening` and `no-object-parameters` off since 0.4.0; `vite.config.ts` turns both on
again.

None fights the preset or Effect's guide (`node_modules/effect/AGENTS.md`): `no-runtime-typeof` agrees with its rule to
use `Predicate` rather than hand-written guards; `require-safety-comment-for-type-assertion` works beside the preset's
`typescript/no-unsafe-type-assertion`; `require-readable-spacing` adds blank lines oxfmt keeps.

## Updating

Diff upstream's `src/` between the commit above and the new one, port what applies to the rules here, run
`pnpm test:rules` and `pnpm lint`, and update this file. On an update of the preset, see what it turned off or took in:
a rule of the first list it now has is removed here. Do not copy the folder over.
