// SPDX-License-Identifier: GPL-2.0-or-later
// The launcher's pages: a page of PISCO's own origin, served by `pisco serve` at /launcher/ (built into dist/). In
// development, what is not the launcher's (the API, the player, the apps' files) comes from the PISCO running on this
// computer.
import { fileURLToPath } from "node:url";
import tailwindcss from "@tailwindcss/vite";
import { defineConfig } from "vite-plus";

// The mocks' CSS and the logo live outside this package (docs/), and are read from there, unchanged.
const repository = fileURLToPath(new URL("../../..", import.meta.url));

const pisco = process.env["PISCO_LOCAL"] ?? "http://127.0.0.1:7472";

// PISCO answers its own origin only (docs/spec/local.md): the request goes as from a page of it.
const fromPisco = Object.fromEntries(
  ["/v1/", "/play/", "/images/", "/files/", "/net/"].map((path) => [
    path,
    { target: pisco, changeOrigin: true, ws: path === "/net/", headers: { Origin: pisco } },
  ]),
);

// PISCO's own headers: the player shares memory only if the page around it is isolated too.
const headers = {
  "Cross-Origin-Opener-Policy": "same-origin",
  "Cross-Origin-Embedder-Policy": "require-corp",
  "Cross-Origin-Resource-Policy": "same-origin",
};

export default defineConfig({
  plugins: [tailwindcss()],
  base: "/launcher/",
  build: { outDir: "dist", emptyOutDir: true },
  server: { fs: { allow: [repository] }, headers, proxy: fromPisco },
  preview: { headers, proxy: fromPisco },
});
