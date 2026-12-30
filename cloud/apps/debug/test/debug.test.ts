// SPDX-License-Identifier: GPL-2.0-or-later
import { NodeServices } from "@effect/platform-node";
import { assert, describe, it, layer } from "@effect/vitest";
import { Effect, FileSystem, Layer, Path } from "effect";
import { LocalDebug, localRuns } from "../scripts/local-debug.ts";
import { writeKey } from "../scripts/make-key.ts";
import { pullRun } from "../scripts/read-runs.ts";
import { labelOf } from "../src/keys.ts";
import { send } from "./send.ts";

// The keys of these tests: "pisco_" and 43 times a letter; their sha256, by `printf %s <key> | shasum -a 256`.
const mine = `pisco_${"A".repeat(43)}`;
const other = `pisco_${"B".repeat(43)}`;

const known = [
  { label: "mine", sha256: "23721ad694d8949878d24c48ac9107fa56edaa051d16f886fcf4547284180787" },
  { label: "other", sha256: "82b0a01d3094e5a7506f8ea2c3e58dc93b81f6c1132c1b35c5e2f93231f53b67" },
];

const text = (value: string) => new TextEncoder().encode(value);

const stored = Effect.fn("stored")(function* (key: string) {
  const { bucket } = yield* LocalDebug;

  return yield* Effect.promise(async () => (await (await bucket.get(key))?.text()) ?? null);
});

const roomy = Layer.provideMerge(localRuns, LocalDebug.with(known, { samples: 1000, files: 1000 }));

layer(Layer.mergeAll(roomy, NodeServices.layer))("the debug Worker", (it) => {
  it.effect("keeps a file under its key's label, and what is there stays when it is sent again", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalDebug;
      const file = `${url}/runs/20261230-141502-once/samples/000001.json.gz`;
      const key = "runs/20261230/mine/20261230-141502-once/samples/000001.json.gz";
      const first = yield* send(file, { key: mine, body: text("first") });
      assert.strictEqual(first.status, 201);
      const again = yield* send(file, { key: mine, body: text("second") });
      assert.strictEqual(again.status, 200);
      assert.strictEqual(yield* stored(key), "first");
      const theirs = yield* send(file, { key: other, body: text("theirs") });
      assert.strictEqual(theirs.status, 201);
      assert.strictEqual(yield* stored(key), "first");
      assert.strictEqual(yield* stored(key.replace("/mine/", "/other/")), "theirs");
    }),
  );

  it.effect("keeps nothing without a key it knows", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalDebug;
      const file = `${url}/runs/20261230-141502-nokey/files/start.json`;

      for (const key of [null, `pisco_${"C".repeat(43)}`, mine.slice(0, -1), `${mine}A`, known[0]?.sha256 ?? "", ""]) {
        const answer = yield* send(file, { key, body: text("x") });
        assert.strictEqual(answer.status, 401, String(key));
      }

      for (const label of ["mine", "other"]) {
        assert.isNull(yield* stored(`runs/20261230/${label}/20261230-141502-nokey/files/start.json`));
      }
    }),
  );

  it.effect("only adds: no address reads, changes or deletes, with a key or without", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalDebug;
      const file = `${url}/runs/20261230-141502-adds/files/start.json`;
      assert.strictEqual((yield* send(file, { key: mine, body: text("kept") })).status, 201);

      for (const method of ["GET", "HEAD", "DELETE", "POST", "PATCH", "OPTIONS"]) {
        for (const key of [mine, null]) {
          const answer = yield* send(file, { key, method });
          assert.strictEqual(answer.status, 405, method);
          assert.strictEqual(answer.headers["allow"], "PUT");
          assert.notInclude(answer.body, "kept");
        }
      }

      assert.strictEqual(yield* stored("runs/20261230/mine/20261230-141502-adds/files/start.json"), "kept");
      assert.strictEqual((yield* send(`${url}/runs/`, { key: mine, method: "GET" })).status, 404);
      assert.strictEqual((yield* send(`${url}/`, { key: mine, method: "GET" })).status, 404);
    }),
  );

  it.effect("takes a sample of 256 KiB and a file of 8 MiB, and not a byte more", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalDebug;
      const samples = `${url}/runs/20261230-141502-size/samples`;
      const files = `${url}/runs/20261230-141502-size/files`;
      const put = (file: string, bytes: number) => send(file, { key: mine, body: new Uint8Array(bytes) });
      assert.strictEqual((yield* put(`${samples}/000001.json.gz`, 262_144)).status, 201);
      assert.strictEqual((yield* put(`${samples}/000002.json.gz`, 262_145)).status, 413);
      assert.strictEqual((yield* put(`${files}/a.png`, 8_388_608)).status, 201);
      assert.strictEqual((yield* put(`${files}/b.png`, 8_388_609)).status, 413);
      const unsaid = yield* send(`${files}/c.png`, { key: mine, body: new Uint8Array(10), unsaid: true });
      assert.strictEqual(unsaid.status, 411);
      assert.isNull(yield* stored("runs/20261230/mine/20261230-141502-size/files/b.png"));
      assert.isNull(yield* stored("runs/20261230/mine/20261230-141502-size/files/c.png"));
    }),
  );

  it.effect("is read by its own script: a run's files in a folder, each fetched once", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalDebug;
      const fs = yield* FileSystem.FileSystem;
      const path = yield* Path.Path;
      const into = yield* fs.makeTempDirectoryScoped({ prefix: "pisco-runs-" });
      const run = "20261230-141502-pull";
      yield* send(`${url}/runs/${run}/files/start.json`, { key: mine, body: text("start") });
      yield* send(`${url}/runs/${run}/samples/000001.json.gz`, { key: mine, body: text("one") });
      yield* send(`${url}/runs/20261230-141502-near/files/start.json`, { key: mine, body: text("another run") });
      assert.deepStrictEqual(yield* pullRun(run, into), { folder: path.join(into, run), files: 2, fetched: 2 });
      assert.strictEqual(yield* fs.readFileString(path.join(into, run, "files", "start.json")), "start");
      assert.strictEqual(yield* fs.readFileString(path.join(into, run, "samples", "000001.json.gz")), "one");
      assert.strictEqual((yield* pullRun(run, into)).fetched, 0);
      assert.strictEqual((yield* Effect.flip(pullRun("20261230-141502-none", into)))._tag, "RunsError");
      assert.strictEqual((yield* Effect.flip(pullRun("../up", into)))._tag, "RunsError");
    }).pipe(Effect.scoped),
  );
});

layer(LocalDebug.with(known, { samples: 2, files: 2 }))("the debug Worker's limits", (it) => {
  it.effect("count by key, samples and files apart, and say when to come again", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalDebug;
      const sample = (n: number) => `${url}/runs/20261230-141502-many/samples/00000${n}.json.gz`;
      // Five: a new minute may begin among them, and two more are let through then.
      const answers = yield* Effect.forEach([1, 2, 3, 4, 5], (n) => send(sample(n), { key: mine, body: text("x") }));
      const refused = answers.filter(({ status }) => status === 429);
      assert.isAtLeast(refused.length, 1);
      assert.isAtLeast(answers.filter(({ status }) => status === 201).length, 2);
      assert.strictEqual(refused[0]?.headers["retry-after"], "60");
      assert.strictEqual((yield* send(sample(1), { key: other, body: text("x") })).status, 201);
      const file = `${url}/runs/20261230-141502-many/files/start.json`;
      assert.strictEqual((yield* send(file, { key: mine, body: text("x") })).status, 201);
    }),
  );
});

describe("a new key", () => {
  it.effect("is in its file alone, and is the one its list entry knows", () =>
    Effect.gen(function* () {
      const fs = yield* FileSystem.FileSystem;
      const path = yield* Path.Path;
      const file = path.join(yield* fs.makeTempDirectoryScoped({ prefix: "pisco-key-" }), "key");
      const entry = yield* writeKey("laptop", file);
      const key = (yield* fs.readFileString(file)).trim();
      assert.strictEqual(yield* Effect.promise(() => labelOf(`Bearer ${key}`, [entry])), "laptop");
      assert.notInclude(JSON.stringify(entry), key);
      assert.strictEqual((yield* fs.stat(file)).mode & 0o777, 0o600);
      yield* Effect.flip(writeKey("laptop", file));
      assert.strictEqual((yield* fs.readFileString(file)).trim(), key);
      assert.strictEqual((yield* Effect.flip(writeKey("A Person", `${file}-2`)))._tag, "KeyError");
    }).pipe(Effect.scoped, Effect.provide(NodeServices.layer)),
  );
});
