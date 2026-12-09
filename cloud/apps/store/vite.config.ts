// SPDX-License-Identifier: GPL-2.0-or-later
import tailwindcss from "@tailwindcss/vite";
import { plugin } from "effect/ui/html/HtmlServerVite";
import { existsSync } from "node:fs";
import { readFile } from "node:fs/promises";
import { fileURLToPath } from "node:url";
import type { Plugin } from "vite-plus";
import { defineConfig } from "vite-plus";
import { readRelease } from "./src/release/read.ts";

// The mocks' CSS and the logo live outside this package (docs/), and are read from there, unchanged.
const repository = fileURLToPath(new URL("../../..", import.meta.url));

// In development, what the store does not make itself (the catalogue, the player, the apps' files) comes from a site:
// production, or one of yours (`pnpm dev <tree>` in cloud/, then PISCO_SITE=http://127.0.0.1:8788).
const site = process.env["PISCO_SITE"] ?? "https://pisco.rccpr.tech";

const fromSite = Object.fromEntries(
  ["/catalogue/", "/play/", "/images/", "/files/", "/media/"].map((path) => [
    path,
    { target: site, changeOrigin: true },
  ]),
);

// The site's own headers (apps/site/src/respond.ts): an app in its frame shares memory only if the page around it is
// isolated too.
const headers = {
  "Cross-Origin-Opener-Policy": "same-origin",
  "Cross-Origin-Embedder-Policy": "require-corp",
  "Cross-Origin-Resource-Policy": "same-origin",
};

// Vite sends `server.headers` with the files it serves, not with the pages the server renders: every response gets
// them here, so that a page in development is isolated as on the site (building in a tab needs it).
const isolated: Plugin = {
  name: "store:isolated",
  configureServer: (server) => {
    server.middlewares.use((_request, response, next) => {
      for (const [name, value] of Object.entries(headers)) {
        response.setHeader(name, value);
      }

      next();
    });
  },
};

// The preview answers an address with no file as Cloudflare's assets do with `not_found_handling: "404-page"`.
const notFoundPage: Plugin = {
  name: "store:not-found-page",
  configurePreviewServer: (server) => () => {
    server.middlewares.use((request, response, next) => {
      // Vite has already put the file's name in place of a page's address, when there is one.
      const { pathname } = new URL(request.url ?? "/", "http://localhost");

      if (pathname.endsWith(".html") && existsSync(new URL(`dist${pathname}`, import.meta.url))) {
        next();

        return;
      }

      readFile(new URL("dist/404.html", import.meta.url)).then((page) => {
        response.writeHead(404, { ...headers, "Content-Type": "text/html; charset=utf-8" }).end(page);
      }, next);
    });
  },
};

// A build needs the release (the page that installs it would have no line to show); a development server can do without.
const releaseFor = async (command: "build" | "serve") => {
  try {
    return await readRelease();
  } catch (error) {
    if (command === "build") {
      throw error;
    }

    process.stderr.write(`the release of pisco was not read: ${String(error)}\n`);

    return null;
  }
};

export default defineConfig(async ({ command }) => ({
  define: { "import.meta.env.VITE_PISCO_RELEASE": JSON.stringify(JSON.stringify(await releaseFor(command))) },
  plugins: [tailwindcss(), plugin({ entry: "/src/entry.server.ts" }), notFoundPage, isolated],
  server: { fs: { allow: [repository] }, headers, proxy: fromSite },
  preview: { headers, proxy: fromSite },
}));
