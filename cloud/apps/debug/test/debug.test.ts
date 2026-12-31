// SPDX-License-Identifier: GPL-2.0-or-later
import { fileURLToPath } from "node:url";
import { NodeServices } from "@effect/platform-node";
import { assert, describe, it, layer } from "@effect/vitest";
import { Effect, FileSystem, Layer, Path, Schema } from "effect";
import { Digest, SecureRandom } from "effect/crypto";
import { addTester, listTesters, revokeTester } from "../scripts/enrolment.ts";
import { LocalDebug, localAccount } from "../scripts/local-debug.ts";
import type { Limits } from "../scripts/local-debug.ts";
import { writeKey } from "../scripts/new-key.ts";
import { pullRun } from "../scripts/read-runs.ts";
import { send } from "./send.ts";

// The keys of these tests: "pisco_" and 43 times a letter; their sha256, by `printf %s <key> | shasum -a 256`.
const mine = `pisco_${"A".repeat(43)}`;
const other = `pisco_${"B".repeat(43)}`;

const fingerprints = {
  mine: "23721ad694d8949878d24c48ac9107fa56edaa051d16f886fcf4547284180787",
  other: "82b0a01d3094e5a7506f8ea2c3e58dc93b81f6c1132c1b35c5e2f93231f53b67",
};

const text = (value: string) => new TextEncoder().encode(value);

// Requests and the status each is answered with, by every place that takes runs: a developer's collector is sent the same
// table (tests/debug-send.mjs).
const Table = Schema.fromJsonString(
  Schema.Struct({
    requests: Schema.Array(
      Schema.Struct({
        what: Schema.String,
        method: Schema.optionalKey(Schema.String),
        path: Schema.String,
        bytes: Schema.Int,
        says: Schema.optionalKey(Schema.NullOr(Schema.Int)),
        status: Schema.Int,
      }),
    ),
  }),
);

const tableFile = fileURLToPath(new URL("../../../../tests/debug-addresses.json", import.meta.url));

const put = (file: string, bytes: number) => send(file, { key: mine, body: new Uint8Array(bytes) });

const say = (file: string, says: number | null) => send(file, { key: mine, body: new Uint8Array(1), says });

const stored = Effect.fn("stored")(function* (key: string) {
  const { bucket } = yield* LocalDebug;

  return yield* Effect.promise(async () => (await (await bucket.get(key))?.text()) ?? null);
});

// The Worker with both testers let in.
const debug = (limits: Limits) =>
  Layer.effectDiscard(
    Effect.all([addTester("mine", fingerprints.mine), addTester("other", fingerprints.other)], { discard: true }),
  ).pipe(Layer.provideMerge(localAccount), Layer.provideMerge(LocalDebug.with(limits)));

layer(Layer.merge(debug({ samples: 1000, files: 1000 }), NodeServices.layer))("the debug Worker", (it) => {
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

      for (const key of [null, `pisco_${"C".repeat(43)}`, mine.slice(0, -1), `${mine}A`, fingerprints.mine, ""]) {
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
      assert.strictEqual((yield* put(`${samples}/000001.json.gz`, 262_144)).status, 201);
      assert.strictEqual((yield* say(`${samples}/000002.json.gz`, 262_145)).status, 413);
      assert.strictEqual((yield* put(`${files}/a.png`, 8_388_608)).status, 201);
      assert.strictEqual((yield* say(`${files}/b.png`, 8_388_609)).status, 413);
      const unsaid = yield* say(`${files}/c.png`, null);
      assert.strictEqual(unsaid.status, 411);
      assert.isNull(yield* stored("runs/20261230/mine/20261230-141502-size/files/b.png"));
      assert.isNull(yield* stored("runs/20261230/mine/20261230-141502-size/files/c.png"));
    }),
  );

  it.effect("answers the table of requests as a developer's collector does", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalDebug;
      const fs = yield* FileSystem.FileSystem;
      const { requests } = yield* fs.readFileString(tableFile).pipe(Effect.flatMap(Schema.decodeUnknownEffect(Table)));
      assert.isAbove(requests.length, 20);

      for (const { what, method, path, bytes, says, status } of requests) {
        const answer = yield* send(url + path, {
          key: mine,
          body: new Uint8Array(bytes),
          ...(method === undefined ? null : { method }),
          ...(says === undefined ? null : { says }),
        });

        assert.strictEqual(answer.status, status, what);
      }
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
      assert.strictEqual(yield* fs.readFileString(path.join(into, run, "mine", "files", "start.json")), "start");
      assert.strictEqual(yield* fs.readFileString(path.join(into, run, "mine", "samples", "000001.json.gz")), "one");
      assert.strictEqual((yield* pullRun(run, into)).fetched, 0);
      assert.strictEqual((yield* Effect.flip(pullRun("20261230-141502-none", into)))._tag, "NoSuchRun");
    }).pipe(Effect.scoped),
  );

  it.effect("lets a tester in and out while it runs", () =>
    Effect.gen(function* () {
      const { url, bucket } = yield* LocalDebug;
      const fs = yield* FileSystem.FileSystem;
      const file = `${yield* fs.makeTempDirectoryScoped({ prefix: "pisco-key-" })}/key`;
      const fingerprint = yield* writeKey(file);
      const key = (yield* fs.readFileString(file)).trim();
      const run = `${url}/runs/20261230-141502-inout/files`;
      const put = (name: string) => send(`${run}/${name}`, { key, body: text(name) });
      assert.strictEqual((yield* put("early.txt")).status, 401);
      yield* addTester("laptop", fingerprint);
      assert.strictEqual((yield* put("in.txt")).status, 201);
      assert.strictEqual((yield* put("in.txt")).status, 200);
      yield* revokeTester("laptop");
      assert.strictEqual((yield* put("late.txt")).status, 401);
      const { objects } = yield* Effect.promise(() => bucket.list({ prefix: "runs/20261230/laptop/" }));
      assert.deepStrictEqual(
        objects.map((object) => object.key),
        ["runs/20261230/laptop/20261230-141502-inout/files/in.txt"],
      );
    }).pipe(Effect.scoped, Effect.provide([Digest.layerWebCrypto, SecureRandom.layerWebCrypto])),
  );

  it.effect("has a label and a key once each in its list, and says when one is not there", () =>
    Effect.gen(function* () {
      const fresh = "0".repeat(64);
      assert.strictEqual((yield* Effect.flip(addTester("mine", fresh)))._tag, "AlreadyThere");
      const twice = yield* Effect.flip(addTester("another", fingerprints.mine));
      assert.include(twice.message, "as mine");
      assert.strictEqual((yield* Effect.flip(revokeTester("nobody")))._tag, "NoSuchTester");
      assert.deepStrictEqual(
        (yield* listTesters).map(({ label }) => label),
        ["mine", "other"],
      );
    }),
  );

  it.effect("keeps one of several sent at once under one name, whole", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalDebug;
      const file = `${url}/runs/20261230-141502-race/files/log.txt`;
      const bodies = ["a", "b", "c", "d", "e", "f"].map((letter) => letter.repeat(50_000));

      const answers = yield* Effect.forEach(bodies, (body) => send(file, { key: mine, body: text(body) }), {
        concurrency: 6,
      });

      assert.deepStrictEqual(
        answers.map(({ status }) => status).sort((a, b) => a - b),
        [200, 200, 200, 200, 200, 201],
      );
      const winner = bodies[answers.findIndex(({ status }) => status === 201)];
      assert.strictEqual(yield* stored("runs/20261230/mine/20261230-141502-race/files/log.txt"), winner);
    }),
  );

  it.effect("answers as the README says: the words, the type, and isolated", () =>
    Effect.gen(function* () {
      const { url } = yield* LocalDebug;
      const answer = yield* send(`${url}/runs/20261230-141502-says/files/a.txt`, { key: mine, body: text("") });
      assert.deepStrictEqual([answer.status, answer.body], [201, "Kept"]);
      assert.strictEqual(answer.headers["content-type"], "text/plain; charset=utf-8");
      assert.strictEqual(answer.headers["cache-control"], "no-store");
      assert.strictEqual(answer.headers["cross-origin-embedder-policy"], "require-corp");
      const refused = yield* send(`${url}/runs/20261230-141502-says/files/a.txt`, { key: null, body: text("") });
      assert.deepStrictEqual([refused.body, refused.headers["www-authenticate"]], ["This key is not known", "Bearer"]);
    }),
  );
});

layer(debug({ samples: 1000, files: 1000 }))("the debug Worker without its database", (it) => {
  it.effect("keeps nothing and says to come again: no key is taken for known, or for unknown", () =>
    Effect.gen(function* () {
      const { url, bucket, database } = yield* LocalDebug;
      yield* Effect.promise(() => database.prepare("DROP TABLE testers").run());

      for (const key of [mine, `pisco_${"C".repeat(43)}`]) {
        const answer = yield* send(`${url}/runs/20261230-141502-down/files/a.txt`, { key, body: text("x") });
        assert.deepStrictEqual([answer.status, answer.headers["retry-after"]], [503, "10"]);
      }

      assert.strictEqual((yield* Effect.promise(() => bucket.list())).objects.length, 0);
    }),
  );
});

layer(debug({ samples: 2, files: 2 }))("the debug Worker's limits", (it) => {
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
  it.effect("is in its file alone, which only its user can read, and no other is written over it", () =>
    Effect.gen(function* () {
      const fs = yield* FileSystem.FileSystem;
      const path = yield* Path.Path;
      const file = path.join(yield* fs.makeTempDirectoryScoped({ prefix: "pisco-key-" }), "key");
      const fingerprint = yield* writeKey(file);
      const key = (yield* fs.readFileString(file)).trim();
      assert.match(key, /^pisco_[A-Za-z0-9_-]{43}$/);
      assert.match(fingerprint, /^[0-9a-f]{64}$/);
      assert.strictEqual((yield* fs.stat(file)).mode & 0o777, 0o600);
      yield* Effect.flip(writeKey(file));
      assert.strictEqual((yield* fs.readFileString(file)).trim(), key);
    }).pipe(Effect.scoped, Effect.provide([NodeServices.layer, Digest.layerWebCrypto, SecureRandom.layerWebCrypto])),
  );
});
