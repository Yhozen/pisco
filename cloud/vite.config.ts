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
  "apps/launcher/test/e2e/*.md",
  "tools/oxlint/anti-slop/**",
  "pnpm-lock.yaml",
];

export default defineConfig({
  lint: {
    extends: [cloudflare],
    env: cloudflare.env,
    ignorePatterns: [...cloudflare.ignorePatterns, ...notOurs],
    options: { typeAware: true, denyWarnings: true },
    jsPlugins: [
      { name: "anti-slop", specifier: "./tools/oxlint/anti-slop/index.ts" },
      { name: "anti-slop-effect", specifier: "./tools/oxlint/anti-slop/effect/index.ts" },
    ],
    rules: {
      "oxc/no-accumulating-spread": "error",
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
