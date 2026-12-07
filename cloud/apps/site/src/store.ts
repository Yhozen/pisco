// SPDX-License-Identifier: GPL-2.0-or-later
// The store's pages (apps/store's build, put in the bucket under store/ by catalogue.yml), at the addresses that are
// not one of the bucket's roots.
import { serveObject } from "./bucket.ts";
import { cacheControlOf, pageKeyOf, shortLived, storeHomeKey, storeNotFoundKey } from "./paths.ts";
import { isolation, plain, withIsolation } from "./respond.ts";
import type { Env } from "./worker.ts";

const kept = async (request: Request, bucket: R2Bucket, key: string): Promise<Response | null> => {
  const response = await serveObject(request, bucket, key, cacheControlOf(key));

  return response.status === 404 ? null : response;
};

// The store's first page, or null while the bucket has no store.
export const storeHome = (request: Request, bucket: R2Bucket): Promise<Response | null> =>
  kept(request, bucket, storeHomeKey);

// The store's own page for an address with no file: an app added to the catalogue after the pages were made is drawn
// there, in the browser, from the site's catalogue. Still a 404.
const notFound = async (request: Request, bucket: R2Bucket): Promise<Response> => {
  const page = await bucket.get(storeNotFoundKey);

  if (page === null) {
    return plain(404, "Not found");
  }

  const headers = new Headers(isolation);
  headers.set("Content-Type", "text/html; charset=utf-8");
  headers.set("Cache-Control", shortLived);

  if (request.method === "HEAD") {
    await page.body.cancel();

    return new Response(null, { status: 404, headers });
  }

  return new Response(page.body, { status: 404, headers });
};

export const storePage = async (request: Request, env: Env, pathname: string): Promise<Response> => {
  const key = pageKeyOf(pathname);
  const page = key === null ? null : await kept(request, env.BUCKET, key);

  if (page !== null) {
    return page;
  }

  // The Worker's own files (the logo, the Soon page).
  const own = await env.ASSETS.fetch(request);

  return own.status === 404 ? notFound(request, env.BUCKET) : withIsolation(own);
};
