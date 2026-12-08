// SPDX-License-Identifier: GPL-2.0-or-later
// PISCO Play's mocks: three directions for the launcher's look (docs/design/launcher/). Client-rendered, no data
// from anywhere: the games are in src/games.ts.
import { fileURLToPath } from "node:url";
import tailwindcss from "@tailwindcss/vite";
import { defineConfig } from "vite-plus";

// Doom's frame and the logo are read from docs/, unchanged.
const repository = fileURLToPath(new URL("../../..", import.meta.url));

export default defineConfig({
  plugins: [tailwindcss()],
  base: "./",
  build: { outDir: "dist", emptyOutDir: true },
  server: { fs: { allow: [repository] } },
});
