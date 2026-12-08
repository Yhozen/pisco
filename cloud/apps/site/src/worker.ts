// SPDX-License-Identifier: GPL-2.0-or-later
import { serveObject } from "./bucket.ts";
import { cataloguePage } from "./catalogue.ts";
import { targetOf } from "./paths.ts";
import { plain, withIsolation } from "./respond.ts";
import { storeHome, storePage } from "./store.ts";

export interface Env {
  readonly BUCKET: R2Bucket;
  readonly ASSETS: Fetcher;
}

export default {
  async fetch(request: Request, env: Env): Promise<Response> {
    if (request.method !== "GET" && request.method !== "HEAD") {
      return plain(405, "Method not allowed", { Allow: "GET, HEAD" });
    }

    const url = new URL(request.url);
    const target = targetOf(url.pathname);

    switch (target.kind) {
      case "home":
        return (
          (await storeHome(request, env.BUCKET)) ??
          (await cataloguePage(request, env.BUCKET, "/catalogue/")) ??
          withIsolation(await env.ASSETS.fetch(request))
        );

      case "catalogue":
        return (await cataloguePage(request, env.BUCKET, null)) ?? plain(404, "Not found");

      case "assets":
        return storePage(request, env, url.pathname);
      case "redirect":
        return plain(301, "Moved", { Location: `${target.location}${url.search}` });
      case "missing":
        return plain(404, "Not found");
      case "bucket":
        return serveObject(request, env.BUCKET, target.key, target.cacheControl);
    }
  },
} satisfies ExportedHandler<Env>;
