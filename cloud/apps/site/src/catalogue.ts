// SPDX-License-Identifier: GPL-2.0-or-later
import { Option, Schema } from "effect";
import { cataloguePageKey, catalogueIndexKey, shortLived } from "./paths.ts";
import { isolation } from "./respond.ts";

const Catalogue = Schema.Struct({
  pisco: Schema.String,
  apps: Schema.Array(
    Schema.Struct({
      name: Schema.String,
      app: Schema.String,
      needs: Schema.String,
      needs_gpu: Schema.optional(Schema.Boolean),
    }),
  ),
});

type Catalogue = typeof Catalogue.Type;

export interface Runnable {
  readonly name: string;
  readonly href: string;
}

const appName = /^[a-z0-9][a-z0-9._-]*$/;
const version = /^[0-9A-Za-z][0-9A-Za-z.+-]*$/;

export const playHref = (pisco: string, app: string, needsGpu: boolean): string =>
  `/play/${pisco}/?app=${app}${needsGpu ? "&needs=webgpu" : ""}`;

const readCatalogue = async (bucket: R2Bucket): Promise<Option.Option<Catalogue>> => {
  const object = await bucket.get(catalogueIndexKey);

  if (object === null) {
    return Option.none();
  }

  return Schema.decodeUnknownOption(Catalogue)(await object.json());
};

export const runnableApps = async (bucket: R2Bucket): Promise<ReadonlyArray<Runnable>> => {
  const catalogue = await readCatalogue(bucket);

  if (Option.isNone(catalogue) || !version.test(catalogue.value.pisco)) {
    return [];
  }

  const { pisco, apps } = catalogue.value;

  const published = apps.filter(
    (entry) => entry.needs === "pull" && appName.test(entry.app) && entry.name === entry.app,
  );

  const exported = await Promise.all(
    published.map(async (entry) => (await bucket.head(`images/${entry.app}/${pisco}/index.json`)) !== null),
  );

  return published
    .filter((_, index) => exported[index] === true)
    .map((entry) => ({ name: entry.name, href: playHref(pisco, entry.app, entry.needs_gpu === true) }));
};

const runLink = (href: string) =>
  `<br><a class="run" href="${href}" style="display:inline-block;margin-top:.4em;font-weight:600">Run it here</a>`;

export const cataloguePage = async (
  request: Request,
  bucket: R2Bucket,
  base: string | null,
): Promise<Response | null> => {
  const page = await bucket.get(cataloguePageKey);

  if (page === null) {
    return null;
  }

  const headers = new Headers(isolation);
  headers.set("Content-Type", "text/html; charset=utf-8");
  headers.set("Cache-Control", shortLived);

  if (request.method === "HEAD") {
    await page.body.cancel();

    return new Response(null, { headers });
  }

  const runnable = await runnableApps(bucket);
  let rewriter = new HTMLRewriter();

  if (base !== null) {
    rewriter = rewriter.on("head", {
      element: (element) => {
        element.prepend(`<base href="${base}">`, { html: true });
      },
    });
  }

  for (const app of runnable) {
    rewriter = rewriter.on(`tr[id="${app.name}"] > td:first-child`, {
      element: (element) => {
        element.append(runLink(app.href), { html: true });
      },
    });
  }

  return rewriter.transform(new Response(page.body, { headers }));
};
