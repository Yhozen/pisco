// SPDX-License-Identifier: GPL-2.0-or-later
// TabBuild over the browser's parts (layerWith), with a worker that the test speaks for and OPFS held in memory: a
// page that comes back is given the build from its first event; a worker that fails ends the build failed; a builder
// that does not stop is ended and its build written down cancelled; one build at a time, here and in other tabs; no
// removal while a build runs.
import { assert, describe, it } from "@effect/vitest";
import { Effect, Fiber, Stream } from "effect";
import { TestClock } from "effect/testing";
import { createHash } from "node:crypto";
import type { InstallEvent } from "../src/events.ts";
import { lastJob } from "../src/kept.ts";
import type { BrowserParts, BuildMessage, BuildWorker } from "../src/TabBuild.ts";
import { decodeBundle, oneAtATime, removeLater, TabBuild } from "../src/TabBuild.ts";
import { MemoryFolder } from "./memory.ts";

const input = "ab".repeat(32);

const bundle = {
  schema: 1,
  pisco: "0.3.0",
  apps: [{ name: "hello32", inputs: ["program"] }],
  parts: { pisco: { sha256: "p1", size: 3 } },
};

// The worker the build starts: what was posted to it, and the test speaks for it.
class FakeWorker implements BuildWorker {
  readonly posted: Array<BuildMessage> = [];
  ended = false;
  message: (event: InstallEvent) => void = () => undefined;
  error: (message: string) => void = () => undefined;

  post(message: BuildMessage) {
    this.posted.push(message);
  }

  end() {
    this.ended = true;
  }

  on(event: (event: InstallEvent) => void, error: (message: string) => void) {
    this.message = event;
    this.error = error;
  }
}

const setUp = (o: { readonly held?: boolean; readonly persist?: () => Promise<boolean> } = {}) => {
  const root = new MemoryFolder();
  root.put(`pisco-build/inputs/sha256/${input}`, "MZ");
  const workers: Array<FakeWorker> = [];
  const state = { held: o.held ?? false };

  const parts: BrowserParts = {
    canBuild: () => true,
    opfs: () => Promise.resolve(root),
    bundle: () => Promise.resolve(bundle),
    spawn: () => {
      const worker = new FakeWorker();
      workers.push(worker);

      return worker;
    },
    lockHeld: () => Promise.resolve(state.held),
    withLock: (f) => (state.held ? Promise.resolve(null) : f()),
    persist: o.persist ?? (() => Promise.resolve(true)),
    hasher: () => {
      const hash = createHash("sha256");

      return {
        update: (bytes: Uint8Array) => {
          hash.update(bytes);
        },
        hex: () => hash.digest("hex"),
      };
    },
    stopWait: "10 seconds",
    now: () => 1000,
  };

  return {
    root,
    workers,
    state,
    tab: Effect.provide(
      Effect.map(TabBuild, (service) => service),
      TabBuild.layerWith(parts),
    ),
  };
};

const start = { app: "hello32", version: "0.3.0", input };

// Until the build's promises (OPFS, the bundle) have settled: a few turns of the event loop.
const settled = Effect.promise(
  () =>
    new Promise((resolve) => {
      setTimeout(resolve, 20);
    }),
);

const stepRead: InstallEvent = { event: "step", step: "read", text: "Reading its code" };

describe("TabBuild in a browser", () => {
  it.effect("builder.json is read as tools/builder-bundle.sh writes it, and as BP2's bundles were", () =>
    Effect.gen(function* () {
      const parts = { pisco: { sha256: "p1", size: 3 } };

      const now = yield* Effect.promise(() =>
        decodeBundle({
          schema: 1,
          pisco: "0.3.0",
          apps: [{ name: "tag", inputs: [{ id: "installer", sha256: ["bb"] }] }],
          parts,
        }),
      );

      const before = yield* Effect.promise(() =>
        decodeBundle({ schema: 1, pisco: "0.3.0", apps: [{ name: "hello32", inputs: ["program"] }], parts }),
      );

      assert.deepStrictEqual([now.apps[0]?.inputs[0], before.apps[0]?.inputs[0]], ["installer", "program"]);
    }),
  );

  it.effect("the build starts while the browser still asks the person to keep this site's data (Firefox)", () =>
    Effect.gen(function* () {
      // Firefox's persist() stays pending until the person answers its question.
      const { tab: make, workers } = setUp({ persist: () => new Promise<boolean>(() => {}) });
      const tab = yield* make;

      yield* Effect.forkChild(Stream.runCollect(Stream.take(tab.start(start), 1)));
      yield* settled;

      assert.strictEqual(workers.length, 1);
    }),
  );

  it.effect(
    "the worker is started with the file kept and an id of its own; a page that comes back is given every event",
    () =>
      Effect.gen(function* () {
        const { tab: make, workers } = setUp();
        const tab = yield* make;
        const first = yield* Effect.forkChild(Stream.runCollect(Stream.take(tab.start(start), 2)));
        yield* settled;

        const [worker] = workers;
        assert.isDefined(worker);
        const posted = worker?.posted[0];
        const started = posted !== undefined && "start" in posted ? posted.start : null;

        assert.deepStrictEqual(
          { ...started, inputs: Object.keys(started?.inputs ?? {}) },
          { app: "hello32", id: "hello32-rs", bundle: "/play/0.3.0/builder.json", inputs: ["program"] },
        );

        worker?.message({ event: "start", command: "build", what: "hello32", pisco: "0.3.0" });
        worker?.message(stepRead);
        assert.strictEqual((yield* Fiber.join(first)).length, 2);

        // The page comes back while it builds: the same build, from its first event, not a second one.
        const again = yield* Effect.forkChild(Stream.runCollect(tab.start({ app: "hello32", version: "0.3.0" })));
        yield* settled;
        assert.strictEqual(workers.length, 1);
        assert.strictEqual(yield* tab.building, "hello32");

        worker?.message({ event: "job", id: "hello32-rs", app: "hello32", state: "done" });
        const events = yield* Fiber.join(again);
        assert.deepStrictEqual(
          events.map((e) => e.event),
          ["start", "step", "job"],
        );
        assert.isTrue(worker?.ended);
        assert.isNull(yield* tab.building);
      }),
  );

  it.effect("a worker that fails: the build says the error, and ends failed", () =>
    Effect.gen(function* () {
      const { tab: make, workers } = setUp();
      const tab = yield* make;
      const run = yield* Effect.forkChild(Stream.runCollect(tab.start(start)));
      yield* settled;
      workers[0]?.error("out of memory");

      assert.deepStrictEqual(yield* Fiber.join(run), [
        { event: "error", message: "out of memory" },
        { event: "job", id: "hello32-rs", app: "hello32", state: "failed" },
      ]);
    }),
  );

  it.effect("a builder that does not stop in 10 s is ended; its build is written down cancelled", () =>
    Effect.gen(function* () {
      const { tab: make, workers, root } = setUp();
      root.put(
        "pisco-build/jobs/hello32-rs.json",
        JSON.stringify({ id: "hello32-rs", app: "hello32", state: "running", started: "x" }),
      );
      const tab = yield* make;
      const run = yield* Effect.forkChild(Stream.runCollect(tab.start(start)));
      yield* settled;
      yield* tab.stop;
      assert.deepStrictEqual(workers[0]?.posted.at(-1), { stop: true });

      yield* TestClock.adjust("9 seconds");
      assert.isFalse(workers[0]?.ended);
      yield* TestClock.adjust("1 second");

      const events = yield* Fiber.join(run);
      assert.deepStrictEqual(
        events.map((e) => e.event),
        ["log", "cancelled", "job"],
      );
      assert.match(JSON.stringify(events[0]), /the step it was in is done again next time/);
      assert.isTrue(workers[0]?.ended);
      assert.strictEqual((yield* Effect.promise(() => lastJob(root, "hello32", false)))?.state, "cancelled");
    }),
  );

  it.effect("a builder that stops in time is not ended twice", () =>
    Effect.gen(function* () {
      const { tab: make, workers } = setUp();
      const tab = yield* make;
      const run = yield* Effect.forkChild(Stream.runCollect(tab.start(start)));
      yield* settled;
      yield* tab.stop;
      workers[0]?.message({ event: "cancelled", id: "hello32-rs", app: "hello32", removed: [] });
      workers[0]?.message({ event: "job", id: "hello32-rs", app: "hello32", state: "cancelled" });
      yield* TestClock.adjust("10 seconds");

      assert.deepStrictEqual(
        (yield* Fiber.join(run)).map((e) => e.event),
        ["cancelled", "job"],
      );
    }),
  );

  it.effect("one build at a time: another app in this tab, or any build in another tab, is refused", () =>
    Effect.gen(function* () {
      const first = setUp();
      const tab = yield* first.tab;
      yield* Effect.forkChild(Stream.runDrain(tab.start(start)));
      yield* settled;
      const other = yield* Effect.flip(Stream.runDrain(tab.start({ ...start, app: "stockfish" })));
      assert.match(other.message, /This tab is building another app/);

      const elsewhere = setUp({ held: true });
      const second = yield* elsewhere.tab;
      const refused = yield* Effect.flip(Stream.runDrain(second.start(start)));
      assert.strictEqual(refused.message, oneAtATime);
      assert.strictEqual(elsewhere.workers.length, 0);
      assert.isTrue((yield* second.look({ app: "hello32", version: "0.3.0", input })).elsewhere);
    }),
  );

  it.effect("a build written down as running is stopped only when no tab holds the lock", () =>
    Effect.gen(function* () {
      const job = JSON.stringify({ id: "j", app: "hello32", state: "running", started: "x" });

      const free = setUp();
      free.root.put("pisco-build/jobs/j.json", job);
      assert.strictEqual(
        (yield* (yield* free.tab).look({ app: "hello32", version: "0.3.0", input })).last?.state,
        "interrupted",
      );

      const held = setUp({ held: true });
      held.root.put("pisco-build/jobs/j.json", job);
      assert.strictEqual(
        (yield* (yield* held.tab).look({ app: "hello32", version: "0.3.0", input })).last?.state,
        "running",
      );
    }),
  );

  it.effect("a page with no file, when this tab builds nothing: NotBuilding, so the page looks again", () =>
    Effect.gen(function* () {
      const { tab: make } = setUp();
      const tab = yield* make;
      const error = yield* Effect.flip(Stream.runDrain(tab.start({ app: "hello32", version: "0.3.0" })));

      assert.strictEqual(error._tag, "NotBuilding");
    }),
  );

  it.effect("another tab builds while the lock is held and this tab builds nothing", () =>
    Effect.gen(function* () {
      const held = setUp({ held: true });
      assert.isTrue(yield* (yield* held.tab).elsewhere);

      held.state.held = false;
      assert.isFalse(yield* (yield* held.tab).elsewhere);
    }),
  );

  it.effect("nothing is removed while a build runs in this browser", () =>
    Effect.gen(function* () {
      const { tab: make } = setUp({ held: true });
      const tab = yield* make;

      assert.strictEqual((yield* Effect.flip(tab.remove({ app: "hello32", version: "0.3.0" }))).message, removeLater);
      assert.strictEqual((yield* Effect.flip(tab.free)).message, removeLater);
    }),
  );
});
