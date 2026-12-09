// SPDX-License-Identifier: GPL-2.0-or-later
// A build in this tab's `update` (S6): what the browser said picks the state; a build is started, stopped and taken up
// again once each; the end and Play come from the builder's events; a dropped file is kept only if it is the one.
import { assert, describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { Component } from "effect/ui";
import { Story } from "effect/ui/testing";
import type { TabHere } from "@pisco-cloud/local/TabBuild";
import { ReadFile } from "../src/file/browser.ts";
import { Reading } from "../src/file/fingerprint.ts";
import { BuildInTabMessage, BuildInTabNoDeps, Dropping, InTab, KeepInput, StopTabBuild } from "../src/pages/Build.ts";
import { builder, paint } from "./fixture.ts";

const right = "ab".repeat(32);

const nothing: TabHere = {
  supported: true,
  compiler: false,
  input: false,
  running: false,
  elsewhere: false,
  last: null,
  built: null,
};

const open = (input: string | null = right) =>
  Effect.map(Story.make(BuildInTabNoDeps, { app: "paint", input }), (s) =>
    s.loaded("app", paint).loaded("builder", builder),
  );

const read = (here: Partial<TabHere>) => BuildInTabMessage.ReadTab({ here: { ...nothing, ...here } });

describe("BuildInTab's update", () => {
  it.effect("what the browser has picks the state", () =>
    Effect.gen(function* () {
      const cases: ReadonlyArray<[Partial<TabHere>, string]> = [
        [{ supported: false, input: true }, "Unsupported"],
        [{ input: false }, "NoFile"],
        [{ input: true }, "Ready"],
        [{ input: true, running: true }, "Following"],
        [{ built: { app: "paint", version: "0.3.0", bytes: 1, own: 1, play: "/p" } }, "Done"],
        // Built before, and a later build stopped part way: it is offered to go on.
        [
          {
            input: true,
            built: { app: "paint", version: "0.3.0", bytes: 1, own: 1, play: "/p" },
            last: { id: "j", app: "paint", state: "interrupted" },
          },
          "Ready",
        ],
      ];

      for (const [here, state] of cases) {
        const s = yield* open();
        s.send(read(here));
        assert.strictEqual(s.model.tab._tag, state, JSON.stringify(here));
      }
    }),
  );

  it.effect("a build stopped by a reload or by Stop is offered to go on", () =>
    Effect.gen(function* () {
      for (const state of ["interrupted", "cancelled"] as const) {
        const s = yield* open();
        s.send(read({ input: true, last: { id: "j", app: "paint", state } }));
        assert.deepStrictEqual(s.model.tab, InTab.Ready({ compiler: false, resume: true }));
      }

      const done = yield* open();
      done.send(read({ input: true, last: { id: "j", app: "paint", state: "failed" } }));
      assert.deepStrictEqual(done.model.tab, InTab.Ready({ compiler: false, resume: false }));
    }),
  );

  it.effect("Build it here starts once; Stop asks once; the job's end says how it ended", () =>
    Effect.gen(function* () {
      const s = yield* open();
      s.send(read({ input: true }))
        .send(BuildInTabMessage.ClickedBuild())
        .send(BuildInTabMessage.ClickedBuild());
      assert.strictEqual(s.model.run, 1);

      s.send(BuildInTabMessage.ClickedStop())
        .expectExact(StopTabBuild)
        .resolve(StopTabBuild, Component.noop)
        .send(BuildInTabMessage.ClickedStop());
      assert.deepStrictEqual(s.model.tab, InTab.Following({ stopping: true }));
      assert.deepStrictEqual(s.pending, []);

      s.send(
        BuildInTabMessage.ReceivedEvent({ event: { event: "cancelled", id: "j", app: "paint", removed: [] } }),
      ).send(BuildInTabMessage.ReceivedEvent({ event: { event: "job", id: "j", app: "paint", state: "cancelled" } }));
      assert.strictEqual(s.model.tab._tag, "Stopped");
      assert.strictEqual(s.model.build.state, "cancelled");

      s.send(BuildInTabMessage.ClickedBuild()).send(
        BuildInTabMessage.ReceivedEvent({ event: { event: "job", id: "k", app: "paint", state: "done" } }),
      );
      assert.strictEqual(s.model.run, 2);
      assert.deepStrictEqual(s.model.tab, InTab.Done({ play: "/play/0.3.0/?app=paint&from=opfs" }));
    }),
  );

  it.effect("events that end before the build did: failed, with what was said", () =>
    Effect.gen(function* () {
      const s = yield* open();
      s.send(read({ input: true }))
        .send(BuildInTabMessage.ClickedBuild())
        .send(BuildInTabMessage.EndedEvents());
      assert.deepStrictEqual(s.model.tab, InTab.Failed({ message: "The builder ended before the build did." }));
    }),
  );

  it.effect("a dropped file is kept only when it is the app's", () =>
    Effect.gen(function* () {
      const file = new File(["MZ"], "Paint.exe");
      const s = yield* open(null);
      s.send(read({}))
        .send(BuildInTabMessage.ChoseFiles({ files: [file] }))
        .next(ReadFile, Reading.Done({ hex: "cd".repeat(32) }))
        .end(ReadFile);
      assert.strictEqual(s.model.tab._tag, "NoFile");
      assert.deepStrictEqual(s.pending, []);

      s.send(BuildInTabMessage.ChoseFiles({ files: [file] }))
        .next(ReadFile, Reading.Done({ hex: right }))
        .end(ReadFile)
        .expectExact(KeepInput.make({ file, sha256: right }))
        .resolve(KeepInput, BuildInTabMessage.FailedKeep({ message: "full" }));
      assert.deepStrictEqual(
        s.model.tab,
        InTab.NoFile({ drop: Dropping.Failed({ message: "full" }), compiler: false }),
      );
    }),
  );
});
