// SPDX-License-Identifier: GPL-2.0-or-later
import { NodeServices } from "@effect/platform-node";
import { assert, describe, it, layer } from "@effect/vitest";
import { Effect, FileSystem, Layer, Path } from "effect";
import { sha256Hex } from "../scripts/objects.ts";
import { putTree } from "../scripts/put-tree.ts";
import { smokeKey, writeSmokeTree } from "../scripts/smoke-tree.ts";
import { LocalSite, localStore } from "../scripts/local-site.ts";
import { rawGet } from "./raw-get.ts";
import {
  builderIsServed,
  fileByRange,
  fileCompressed,
  fileWhole,
  logoIsServed,
  pageIsIsolated,
} from "./smoke-checks.ts";

const site = Layer.provideMerge(localStore, LocalSite.layer);
const environment = Layer.mergeAll(site, NodeServices.layer);

const wasm = new Uint8Array([0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00]);

const text = (value: string) => new TextEncoder().encode(value);

const index = text(JSON.stringify({ schemaVersion: 2, manifests: [] }, null, 2).repeat(40));

const writeTree = Effect.fn("writeTree")(function* (files: ReadonlyMap<string, Uint8Array>) {
  const fs = yield* FileSystem.FileSystem;
  const path = yield* Path.Path;
  const root = yield* fs.makeTempDirectoryScoped({ prefix: "pisco-tree-" });

  for (const [key, body] of files) {
    yield* fs.makeDirectory(path.join(root, path.dirname(key)), { recursive: true });
    yield* fs.writeFile(path.join(root, key), body);
  }

  return root;
});

layer(environment)("the site", (it) => {
  it.effect("serves the smoke test's file whole, by range and compressed", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalSite;
      const fs = yield* FileSystem.FileSystem;
      const root = yield* fs.makeTempDirectoryScoped({ prefix: "pisco-smoke-" });
      yield* writeSmokeTree(root);
      yield* putTree(root);
      yield* logoIsServed(url);
      yield* fileWhole(url);
      yield* fileByRange(url);
      yield* fileCompressed(url);
    }).pipe(Effect.scoped),
  );

  it.effect("puts an immutable object once, and a short-lived one every time", () =>
    Effect.gen(function* () {
      const root = yield* writeTree(
        new Map([
          [`images/doom/9.9.9/blobs/sha256/${sha256Hex(wasm)}`, wasm],
          ["images/doom/9.9.9/index.json", index],
        ]),
      );

      const first = yield* putTree(root);
      const second = yield* putTree(root);
      assert.deepStrictEqual([first.put, first.skipped], [2, 0]);
      assert.deepStrictEqual([second.put, second.skipped], [1, 1]);
    }).pipe(Effect.scoped),
  );

  it.effect("refuses a content-addressed name that is not its content's sha256", () =>
    Effect.gen(function* () {
      const root = yield* writeTree(new Map([[`files/sha256/${"0".repeat(64)}`, text("not that")]]));
      const error = yield* Effect.flip(putTree(root));
      assert.strictEqual(error._tag, "TreeError");
    }).pipe(Effect.scoped),
  );

  it.effect("names a module's and an index's type, and keeps the index short-lived", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalSite;
      const blob = yield* rawGet(`${url}/images/doom/9.9.9/blobs/sha256/${sha256Hex(wasm)}`);
      assert.strictEqual(blob.headers["content-type"], "application/wasm");
      assert.strictEqual(blob.headers["cache-control"], "public, max-age=31536000, immutable");
      const json = yield* rawGet(`${url}/images/doom/9.9.9/index.json`, { "Accept-Encoding": "gzip" });
      assert.strictEqual(json.headers["content-type"], "application/json");
      assert.strictEqual(json.headers["content-encoding"], "gzip");
      assert.strictEqual(json.headers["cache-control"], "no-cache");
    }),
  );

  it.effect("sends a builder's list, and a file named by its sha256 that is a module as a module, isolated", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalSite;
      const module = new Uint8Array([...wasm, ...new Uint8Array(2048).fill(7)]);
      const json = text(JSON.stringify({ a: 1 }));
      const drive = text("MZ, a drive's file");

      const builder = {
        schema: 1,
        pisco: "9.9.8",
        parts: { pisco: { sha256: sha256Hex(module), size: module.length } },
      };

      const root = yield* writeTree(
        new Map([
          [`files/sha256/${sha256Hex(module)}`, module],
          [`files/sha256/${sha256Hex(json)}`, json],
          [`files/sha256/${sha256Hex(drive)}`, drive],
          ["play/9.9.8/builder.json", text(JSON.stringify(builder))],
          ["play/9.9.8/builder/index.html", text("<!doctype html><title>PISCO: build in this tab</title>")],
        ]),
      );

      yield* putTree(root);
      yield* builderIsServed(url, "9.9.8");

      const bare = yield* rawGet(`${url}/play/9.9.8/builder`);
      assert.strictEqual(bare.status, 301);
      assert.strictEqual(bare.headers["location"], "/play/9.9.8/builder/");

      const whole = yield* rawGet(`${url}/files/sha256/${sha256Hex(module)}`, { "Accept-Encoding": "gzip" });
      assert.strictEqual(whole.headers["content-type"], "application/wasm");
      assert.strictEqual(whole.headers["content-encoding"], "gzip");

      // any other file of a drive is octet-stream, whatever it holds
      for (const other of [json, drive]) {
        const got = yield* rawGet(`${url}/files/sha256/${sha256Hex(other)}`);
        assert.strictEqual(got.headers["content-type"], "application/octet-stream");
      }
    }).pipe(Effect.scoped),
  );

  it.effect("answers a range past the end with 416, HEAD with the size, and a known ETag with 304", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalSite;
      const file = `${url}/${smokeKey()}`;
      const past = yield* rawGet(file, { Range: "bytes=99999999-" });
      assert.strictEqual(past.status, 416);
      const head = yield* rawGet(file, { "Accept-Encoding": "identity" }, "HEAD");
      assert.strictEqual(head.status, 200);
      assert.isAbove(Number(head.headers["content-length"]), 0);
      const again = yield* rawGet(file, { "Accept-Encoding": "identity", "If-None-Match": head.headers["etag"] ?? "" });
      assert.strictEqual(again.status, 304);
      assert.strictEqual(again.headers["cross-origin-embedder-policy"], "require-corp");
    }),
  );

  it.effect("sends a release's page to its folder, refuses odd paths and writes", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalSite;
      const bare = yield* rawGet(`${url}/play/0.3.0`);
      assert.strictEqual(bare.status, 301);
      assert.strictEqual(bare.headers["location"], "/play/0.3.0/");

      for (const odd of ["/files/sha256/.hidden", "/images/doom", "/files/sha256/nothing-here", "/media//x"]) {
        assert.strictEqual((yield* rawGet(`${url}${odd}`)).status, 404, odd);
      }

      const posted = yield* rawGet(`${url}/`, {}, "POST");
      assert.strictEqual(posted.status, 405);
      assert.strictEqual(posted.headers["cross-origin-opener-policy"], "same-origin");
    }),
  );
});

const row = (name: string) => `<tr id="${name}"><td><b>${name}</b><br><code>${name}</code></td><td>base</td></tr>`;

layer(environment)("the site's first page", (it) => {
  const catalogue = {
    schema: 1,
    pisco: "9.9.9",
    images: "ghcr.io/yhozen/pisco",
    apps: [
      { name: "doom", app: "doom", needs: "pull", needs_gpu: true, base: "base/xbox-series:1" },
      { name: "fastfetch", app: "fastfetch", needs: "pull", needs_gpu: false },
      { name: "cowsay", app: "cowsay", needs: "pull" },
      { name: "tag", app: "tag", needs: "publisher" },
    ],
  };

  const page = `<!doctype html>
<html lang="en"><head><meta charset="utf-8"><title>PISCO: the catalogue</title></head><body>
<p>The same list as JSON: <a href="index.json">index.json</a>.</p>
<table><tbody>
${["doom", "fastfetch", "cowsay", "tag"].map(row).join("\n")}
</tbody></table></body></html>
`;

  it.effect("is not found while the bucket has no store and no catalogue", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalSite;
      const home = yield* rawGet(`${url}/`);

      assert.strictEqual(home.status, 404);
      assert.strictEqual(home.headers["cross-origin-embedder-policy"], "require-corp");
      assert.strictEqual((yield* rawGet(`${url}/catalogue/`)).status, 404);
    }),
  );

  it.effect("is the catalogue's page, with a link to run each published app whose image is on the site", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalSite;

      const root = yield* writeTree(
        new Map([
          ["catalogue/index.json", text(JSON.stringify(catalogue))],
          ["catalogue/index.html", text(page)],
          ["images/doom/9.9.9/index.json", index],
          ["images/fastfetch/9.9.9/index.json", index],
        ]),
      );

      yield* putTree(root);

      const home = yield* rawGet(`${url}/`, { "Accept-Encoding": "identity" });
      const html = home.body.toString("utf8");

      assert.strictEqual(home.status, 200);
      assert.strictEqual(home.headers["cross-origin-embedder-policy"], "require-corp");
      assert.strictEqual(home.headers["cache-control"], "no-cache");
      assert.include(html, '<base href="/catalogue/">');
      assert.include(html, 'href="/play/9.9.9/?app=doom&needs=webgpu"');
      assert.include(html, 'href="/play/9.9.9/?app=fastfetch"');
      assert.notInclude(html, "app=cowsay");
      assert.notInclude(html, "app=tag");

      const own = yield* rawGet(`${url}/catalogue/`);

      assert.notInclude(own.body.toString("utf8"), "<base");
      assert.include(own.body.toString("utf8"), 'href="/play/9.9.9/?app=doom&needs=webgpu"');
      assert.strictEqual((yield* rawGet(`${url}/catalogue`)).headers["location"], "/catalogue/");

      const json = yield* rawGet(`${url}/catalogue/index.json`, { "Accept-Encoding": "identity" });

      assert.strictEqual(json.headers["content-type"], "application/json");
      assert.strictEqual(JSON.parse(json.body.toString("utf8")).pisco, "9.9.9");
    }).pipe(Effect.scoped),
  );
});

layer(environment)("the store", (it) => {
  const store = new Map([
    ["store/index.html", text("<!doctype html><title>PISCO: run anything, anywhere</title><p>home</p>")],
    ["store/apps.html", text("<!doctype html><title>PISCO: apps</title><p>apps</p>")],
    ["store/apps/doom.html", text("<!doctype html><title>PISCO: Doom</title><p>doom</p>")],
    ["store/404.html", text("<!doctype html><title>PISCO: not here</title><p>not here</p>")],
    ["store/assets/index-1a2b.js", text("console.log(1)")],
    ["catalogue/index.html", text("<!doctype html><title>PISCO: the catalogue</title>")],
  ]);

  it.effect("serves its pages at their addresses, and its 404 page for an address with no file", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalSite;
      yield* putTree(yield* writeTree(store));
      yield* pageIsIsolated(url);

      for (const [address, words] of [
        ["/", "home"],
        ["/apps", "apps"],
        ["/apps/doom", "doom"],
      ] as const) {
        const page = yield* rawGet(`${url}${address}`, { "Accept-Encoding": "identity" });

        assert.strictEqual(page.status, 200, address);
        assert.include(page.body.toString("utf8"), `<p>${words}</p>`, address);
        assert.strictEqual(page.headers["cache-control"], "no-cache", address);
        assert.strictEqual(page.headers["cross-origin-embedder-policy"], "require-corp", address);
      }

      const script = yield* rawGet(`${url}/assets/index-1a2b.js`);

      assert.strictEqual(script.headers["content-type"], "text/javascript; charset=utf-8");
      assert.strictEqual(script.headers["cache-control"], "public, max-age=31536000, immutable");

      for (const address of ["/apps/quake", "/store/index.html", "/nowhere/at/all"]) {
        const missing = yield* rawGet(`${url}${address}`);

        assert.strictEqual(missing.status, 404, address);
        assert.include(missing.body.toString("utf8"), "<p>not here</p>", address);
        assert.strictEqual(missing.headers["cross-origin-opener-policy"], "same-origin", address);
      }

      const head = yield* rawGet(`${url}/apps/quake`, {}, "HEAD");

      assert.strictEqual(head.status, 404);
      assert.strictEqual(head.body.byteLength, 0);
    }).pipe(Effect.scoped),
  );

  it.effect("leaves the bucket's roots, the catalogue's page and the Worker's own files as they were", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalSite;

      assert.strictEqual((yield* rawGet(`${url}/images/nope/9.9.9/index.json`)).body.toString("utf8"), "Not found");
      assert.include((yield* rawGet(`${url}/catalogue/`)).body.toString("utf8"), "PISCO: the catalogue");
      yield* logoIsServed(url);
    }),
  );
});

describe("the smoke test's file", () => {
  it("compresses well and is the same every time", () => {
    assert.match(smokeKey(), /^files\/sha256\/[0-9a-f]{64}$/);
    assert.strictEqual(smokeKey(), smokeKey());
  });
});
