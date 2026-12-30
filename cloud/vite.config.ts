// SPDX-License-Identifier: GPL-2.0-or-later
import cloudflare from "@cloudflare/oxlint-config/vite-plus";
import { defineConfig } from "vite-plus";

const notOurs = [
  ".agents/**",
  ".claude/**",
  "apps/store/*.md",
  "apps/store/dist/**",
  "apps/launcher/*.md",
  "apps/launcher/dist/**",
  "apps/launcher/test/e2e/**",
  "tools/oxlint/anti-slop/**",
  "pnpm-lock.yaml",
];

export default defineConfig({
  lint: {
    extends: [cloudflare],
    env: cloudflare.env,
    ignorePatterns: [...cloudflare.ignorePatterns, ...notOurs],
    // typeCheck off: `pnpm typecheck` checks the whole programs, Effect's diagnostics with them.
    options: { typeAware: true, typeCheck: false, denyWarnings: true },
    jsPlugins: [
      { name: "anti-slop", specifier: "./tools/oxlint/anti-slop/index.ts" },
      { name: "anti-slop-effect", specifier: "./tools/oxlint/anti-slop/effect/index.ts" },
    ],
    rules: {
      // Two of anti-slop's rules the preset carries but turns off since 0.4.0: kept.
      "quality/no-known-value-widening": "error",
      "quality/no-object-parameters": "error",
      // anti-slop's rules the preset does not carry (tools/oxlint/anti-slop/UPSTREAM.md).
      "anti-slop/no-module-mocking": "error",
      "anti-slop/no-runtime-typeof": "error",
      "anti-slop/no-shape-in-symbol-names": "error",
      "anti-slop/no-unknown-parameters": "error",
      "anti-slop/require-readable-spacing": "error",
      "anti-slop/require-safety-comment-for-type-assertion": "error",
      "anti-slop-effect/no-manual-effect-error-tag": "error",
      "anti-slop-effect/no-manual-tag-comparison": "error",
      "anti-slop-effect/no-manual-tagged-construction": "error",
      "anti-slop-effect/no-service-constructor-imports": "error",
      "anti-slop-effect/prefer-effect-match": "error",
    },
  },
  fmt: {
    printWidth: 120,
    ignorePatterns: notOurs,
  },
  test: {
    include: ["apps/*/test/**/*.test.ts", "packages/*/test/**/*.test.ts"],
    exclude: ["**/node_modules/**", "apps/site/test/smoke.test.ts"],
    testTimeout: 30_000,
    hookTimeout: 60_000,
  },
});
