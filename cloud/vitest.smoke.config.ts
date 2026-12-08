// SPDX-License-Identifier: GPL-2.0-or-later
import { defineConfig } from "vite-plus";

export default defineConfig({
  test: {
    include: ["apps/site/test/smoke.test.ts"],
    testTimeout: 60_000,
  },
});
