// SPDX-License-Identifier: GPL-2.0-or-later
// A build in this tab (S6) as a person meets it, in each of its states: what the browser has and the builder's events
// come from TabBuild's stand-in (layerFake), which answers as the builder of BP2 does; the page's mounts are given
// what it gives.
import { describe, it } from "@effect/vitest";
import type { Cause } from "effect";
import { Effect, Fiber, Queue, Stream } from "effect";
import { Component, Router } from "effect/ui";
import { HtmlFiles } from "effect/ui/html";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { Locator } from "effect/ui/testing";
import type { InstallEvent } from "@pisco-cloud/local/events";
import type { FakeTab } from "@pisco-cloud/local/TabBuild";
import { TabBuild } from "@pisco-cloud/local/TabBuild";
import { Drag, FollowDrag, ReadFile } from "../src/file/browser.ts";
import { Reading } from "../src/file/fingerprint.ts";
import {
  BuildInTabMessage,
  BuildInTabNoDeps,
  FollowTabBuild,
  KeepInput,
  LookInTab,
  StopTabBuild,
  WatchElsewhere,
} from "../src/pages/Build.ts";
import { builder, cow, paint } from "./fixture.ts";

// Paint's installer, as the fixture's catalogue names it.
const right = "ab".repeat(32);

const button = (name: string) => HtmlLocator.role("button", { name });
const link = (name: string) => HtmlLocator.role("link", { name });

// A build of Paint as the builder says it (docs/building-in-the-page.md#the-events), from nothing kept.
const build: ReadonlyArray<InstallEvent> = [
  { event: "start", command: "build", what: "paint", pisco: "0.3.0", t: 0 },
  { event: "step", step: "compiler", text: "Getting the compiler", total: 98_400_000, t: 0.1 },
  { event: "progress", step: "compiler", bytes: 98_400_000, total: 98_400_000, t: 4 },
  { event: "step-done", step: "compiler", seconds: 4, t: 4.1 },
  { event: "step", step: "check", text: "Checking it is the right file", input: "program", t: 4.1 },
  { event: "step-done", step: "check", seconds: 0.4, t: 4.5 },
  { event: "step", step: "unpack", text: "Unpacking the installer", t: 4.5 },
  { event: "step-done", step: "unpack", seconds: 2.7, t: 7.2 },
  { event: "step", step: "read", text: "Reading its code", program: "paint.exe", t: 7.2 },
  { event: "step-done", step: "read", seconds: 2.9, t: 10.1 },
  { event: "step", step: "compile", text: "Compiling it", program: "paint", t: 10.1 },
  { event: "progress", step: "compile", done: 0, of: 16, t: 10.1 },
  { event: "progress", step: "compile", done: 2, of: 16, t: 60 },
  { event: "log", text: "lift: 16 files of C", t: 60 },
  { event: "progress", step: "compile", done: 16, of: 16, t: 900 },
  { event: "step-done", step: "compile", seconds: 890, t: 900 },
  { event: "step", step: "system", text: "Adding the system it expects", t: 900 },
  { event: "step-done", step: "system", seconds: 17, t: 917 },
  { event: "step", step: "pack", text: "Putting it together", t: 917 },
  { event: "step-done", step: "pack", seconds: 1, t: 918 },
  { event: "built", app: "paint", manifest: "sha256:9e0d", seconds: 918, t: 918 },
  { event: "done", app: "paint", manifest: "sha256:9e0d", t: 918 },
  { event: "job", id: "paint-1", app: "paint", state: "done", t: 918 },
];

// Up to the compile's second piece: it builds.
const building = build.slice(0, 13);

interface Tab {
  readonly tab: TabBuild["Service"];
  readonly events: Queue.Queue<InstallEvent, Cause.Done>;
}

const fake = (tab: FakeTab) =>
  Effect.gen(function* () {
    const events = yield* Queue.unbounded<InstallEvent, Cause.Done>();

    return {
      tab: yield* Effect.provide(
        Effect.map(TabBuild, (service) => service),
        TabBuild.layerFake(tab, events),
      ),
      events,
    };
  });

// What the stand-in's build says, from what the test offered it, until the build's `job`.
const said = ({ tab, events }: Tab, offered: ReadonlyArray<InstallEvent>) =>
  Effect.gen(function* () {
    yield* Queue.offerAll(events, offered);

    return yield* Stream.runCollect(tab.start({ app: "paint", version: builder.pisco, input: right }));
  });

// The page for Paint, its catalogue read, and what this browser has as the stand-in answers.
const open = (tab: Tab, input: string | null = right) =>
  Effect.gen(function* () {
    const here = yield* tab.tab.look({ app: "paint", version: builder.pisco, input });
    const s = yield* HtmlScene.make(BuildInTabNoDeps, { app: "paint", input });

    return s.loaded("app", paint).loaded("builder", builder).mounted(LookInTab, BuildInTabMessage.ReadTab({ here }));
  });

type Opened = Effect.Success<ReturnType<typeof open>>;

const heard = (s: Opened, events: ReadonlyArray<InstallEvent>) =>
  events.reduce((at, event) => at.mounted(FollowTabBuild, BuildInTabMessage.ReceivedEvent({ event })), s);

const started = (run = 1) => FollowTabBuild({ app: "paint", version: builder.pisco, input: right, run });

describe("a build in this tab", () => {
  it.effect("no file yet: the drop zone, with the file's name, size and where to get it; the right file is kept", () =>
    Effect.gen(function* () {
      const tab = yield* fake({ supported: true });
      const s = yield* open(tab, null);
      const file = new File(["MZ"], "Paint.exe");

      s.expectMount(FollowDrag())
        .expect(HtmlLocator.role("group", { name: "Give it your file" }))
        .toHaveText(/Drop Paint\.exe \(58 MB\) here/)
        .expect(Locator.text("Free from The School.", { exact: false }))
        .toExist()
        .expect(link("See school.example"))
        .toHaveAttribute("href", "https://school.example/paint")
        .click(button("Choose the file"))
        .resolve(HtmlFiles.Pick, { opened: true, files: [file] })
        .next(ReadFile, Reading.Done({ hex: right }))
        .end(ReadFile)
        .expectExact(KeepInput.make({ file, sha256: right }))
        .expect(Locator.text("Paint.exe is the right file. Keeping it in this browser…"))
        .toExist()
        .resolve(KeepInput, BuildInTabMessage.KeptInput({ sha256: right }))
        .expectExact(Router.Replace)
        .resolve(Router.Replace, "navigated");
    }),
  );

  it.effect("another file is not kept, and the page says why", () =>
    Effect.gen(function* () {
      const s = yield* open(yield* fake({ supported: true }), null);

      s.expectMount(FollowDrag())
        .mounted(FollowDrag, Drag.Dropped({ files: [new File(["x"], "Paint (1).exe")] }))
        .next(ReadFile, Reading.Done({ hex: "cd".repeat(32) }))
        .end(ReadFile)
        .expect(HtmlLocator.role("alert"))
        .toHaveText(/Paint \(1\)\.exe, 1 KB, is not the file Paint is built from/);
    }),
  );

  it.effect("the file kept: what it costs, then Build it here", () =>
    Effect.gen(function* () {
      const s = yield* open(yield* fake({ supported: true, inputs: [right] }));
      const costs = HtmlLocator.role("list", { name: "What it takes" });

      s.expect(costs)
        .toHaveText(/About 28 MB fetched once, for the compiler, and kept by this browser\./)
        .expect(costs)
        .toHaveText(/Up to 7 GB of memory while it builds: about 2\.5 GB for a small app, more for a large game\./)
        .expect(costs)
        .toHaveText(/About 16 minutes\. An estimate/)
        .expect(costs)
        .toHaveText(/Keep this tab open while it builds\./)
        .expect(costs)
        .toHaveText(/Paint is kept in this browser only, unless the browser needs the space\./)
        .expect(costs)
        .toHaveText(/Your file goes nowhere/)
        .expect(button("Build it here"))
        .toExist();
    }),
  );

  it.effect("the compiler kept already: nothing to fetch", () =>
    Effect.gen(function* () {
      const s = yield* open(yield* fake({ supported: true, compiler: true, inputs: [right] }));

      s.expect(HtmlLocator.role("list", { name: "What it takes" })).toHaveText(/Nothing to fetch/);
    }),
  );

  it.effect("a browser that cannot build: one sentence, and Get PISCO", () =>
    Effect.gen(function* () {
      const s = yield* open(yield* fake({ supported: false }));

      s.expect(HtmlLocator.role("alert"))
        .toHaveText(/This browser cannot build apps here\./)
        .expect(link("Get PISCO"))
        .toHaveAttribute("href", "/get?app=paint")
        .expect(button("Build it here"))
        .toBeAbsent();
    }),
  );

  it.effect("following: the builder's steps as they come, Keep this tab open, and Stop", () =>
    Effect.gen(function* () {
      const tab = yield* fake({ supported: true, inputs: [right] });
      const s = yield* open(tab);
      s.click(button("Build it here")).expectMount(started());
      heard(s, building)
        .expect(HtmlLocator.role("list", { name: "Building Paint" }))
        .toHaveText(/Compiling it: now/)
        .expect(HtmlLocator.role("progressbar", { name: "Compiling it" }))
        .toHaveAttribute("aria-valuetext", "2 of 16 pieces")
        .expect(Locator.text("Building in this tab · experiment"))
        .toExist()
        .expect(HtmlLocator.role("heading", { name: "Keep this tab open" }))
        .toExist()
        .expect(button("Stop building"))
        .toExist();
    }),
  );

  it.effect("stopped, then built again from where it was", () =>
    Effect.gen(function* () {
      const tab = yield* fake({ supported: true, inputs: [right] });
      const s = yield* open(tab);
      s.click(button("Build it here")).expectMount(started());
      heard(s, building).click(button("Stop building")).expectExact(StopTabBuild).resolve(StopTabBuild, Component.noop);

      // The stand-in stops as the builder does: `cancelled`, then the build's job cancelled.
      const stopping = Effect.gen(function* () {
        const fiber = yield* Effect.forkChild(said(tab, []));
        yield* Effect.yieldNow;
        yield* tab.tab.stop;

        return yield* Fiber.join(fiber);
      });

      heard(s, yield* stopping)
        .expect(HtmlLocator.role("heading", { name: "Stopped." }))
        .toExist()
        .expect(Locator.text("What was done is kept; building again starts from there."))
        .toExist()
        .click(button("Go on building"))
        .expectMount(started(2));
    }),
  );

  it.effect("reloaded part way: the build is offered to go on", () =>
    Effect.gen(function* () {
      const tab = yield* fake({
        supported: true,
        inputs: [right],
        last: { id: "paint-1", app: "paint", state: "interrupted" },
      });

      const s = yield* open(tab);

      s.expect(HtmlLocator.role("heading", { name: "Go on building" }))
        .toExist()
        .expect(
          Locator.text(
            "The last build stopped before it ended. What was done is kept; building again starts from there.",
          ),
        )
        .toExist()
        .click(button("Go on building"))
        .expectMount(started());
    }),
  );

  it.effect("done: Play from this browser, with the player that reads it from OPFS", () =>
    Effect.gen(function* () {
      const tab = yield* fake({ supported: true, inputs: [right] });
      const s = yield* open(tab);
      s.click(button("Build it here")).expectMount(started());

      heard(s, yield* said(tab, build))
        .expect(HtmlLocator.role("heading", { name: "Paint is ready." }))
        .toExist()
        .expect(Locator.text("Built in this browser"))
        .toExist()
        .expect(link("Play"))
        .toHaveAttribute("href", "/play/0.3.0/?app=paint&from=opfs")
        .expect(Locator.text("Paint is built in this browser."))
        .toExist();
    }),
  );

  it.effect("failed: what the builder said, and Try again", () =>
    Effect.gen(function* () {
      const tab = yield* fake({ supported: true, inputs: [right] });
      const s = yield* open(tab);
      s.click(button("Build it here")).expectMount(started());

      const failing: ReadonlyArray<InstallEvent> = [
        ...building.slice(0, 7),
        { event: "step-done", step: "unpack", seconds: 1, failed: true },
        { event: "error", message: "pisco: the installer is not one the recipe names" },
        { event: "job", id: "paint-1", app: "paint", state: "failed" },
      ];

      heard(s, yield* said(tab, failing))
        .expect(HtmlLocator.role("heading", { name: "It did not build." }))
        .toExist()
        .expect(Locator.text("pisco: the installer is not one the recipe names"))
        .toExist()
        .click(button("Try again"))
        .expectMount(started(2));
    }),
  );

  it.effect("built before: Play at once", () =>
    Effect.gen(function* () {
      const play = "/play/0.3.0/?app=paint&from=opfs";

      const tab = yield* fake({
        supported: true,
        built: [{ app: "paint", version: "0.3.0", bytes: 51e6, own: 40e6, play }],
      });

      const s = yield* open(tab, null);
      s.expect(link("Play")).toHaveAttribute("href", play);
    }),
  );

  it.effect(
    "started from /check, then the app's page: the page with no file follows the same build, and stops it",
    () =>
      Effect.gen(function* () {
        const tab = yield* fake({ supported: true, inputs: [right] });
        const building = yield* Effect.forkChild(said(tab, build.slice(0, 5)));
        yield* Effect.yieldNow;

        // The app's page links to the build without the file: the page follows the build this tab runs.
        const s = yield* open(tab, null);
        const following = FollowTabBuild({ app: "paint", version: builder.pisco, input: null, run: 1 });
        s.expectMount(following);
        heard(s, build.slice(0, 5))
          .expect(HtmlLocator.role("list", { name: "Building Paint" }))
          .toHaveText(/Checking it is the right file: now/)
          .click(button("Stop building"))
          .expectExact(StopTabBuild)
          .resolve(StopTabBuild, Component.noop);

        yield* tab.tab.stop;
        const rest = (yield* Fiber.join(building)).slice(5);
        heard(s, rest)
          .expect(HtmlLocator.role("heading", { name: "Stopped." }))
          .toExist();
      }),
  );

  it.effect("another tab of this browser builds: said, with nothing to press; when it ends, the card", () =>
    Effect.gen(function* () {
      const s = yield* open(yield* fake({ supported: true, inputs: [right], elsewhere: true }));

      s.expect(HtmlLocator.role("status"))
        .toHaveText("A build is running in another tab of this browser. One at a time.")
        .expect(HtmlLocator.role("button"))
        .toHaveCount(0)
        .expectMount(WatchElsewhere());

      // The other tab's build ends: what the browser has is asked again.
      const here = yield* (yield* fake({ supported: true, inputs: [right] })).tab.look({
        app: "paint",
        version: builder.pisco,
        input: right,
      });

      s.mounted(WatchElsewhere, BuildInTabMessage.FoundLockFree())
        .mounted(LookInTab, BuildInTabMessage.ReadTab({ here }))
        .expect(button("Build it here"))
        .toExist();
    }),
  );

  it.effect("the build ended between the look and the follow: asked again, and Play", () =>
    Effect.gen(function* () {
      const play = "/play/0.3.0/?app=paint&from=opfs";
      const following = FollowTabBuild({ app: "paint", version: builder.pisco, input: null, run: 1 });

      const after = yield* fake({
        supported: true,
        built: [{ app: "paint", version: "0.3.0", bytes: 1, own: 1, play }],
      });

      const here = yield* after.tab.look({ app: "paint", version: builder.pisco, input: null });

      const s = (yield* HtmlScene.make(BuildInTabNoDeps, { app: "paint", input: null }))
        .loaded("app", paint)
        .loaded("builder", builder);

      s.mounted(LookInTab, BuildInTabMessage.ReadTab({ here: { ...here, running: true } }))
        .expectMount(following)
        .mounted(FollowTabBuild, BuildInTabMessage.FoundBuildEnded())
        .mounted(LookInTab, BuildInTabMessage.ReadTab({ here }))
        .expect(HtmlLocator.role("link", { name: "Play" }))
        .toHaveAttribute("href", play)
        .expect(HtmlLocator.role("alert"))
        .toHaveCount(0);
    }),
  );

  it.effect("before it starts, no head says it waits; the check step does not name the input's id", () =>
    Effect.gen(function* () {
      const tab = yield* fake({ supported: true, inputs: [right] });
      const s = yield* open(tab);
      s.expect(Locator.text("Waiting…", { exact: false }))
        .toBeAbsent()
        .click(button("Build it here"))
        .expectMount(started());
      heard(s, build.slice(0, 6))
        .expect(Locator.text("Checking it is the right file", { exact: false }))
        .toExist()
        .expect(Locator.text("program", { exact: false }))
        .toBeAbsent();
    }),
  );

  it.effect("an app the builder does not build: said, with nothing to start", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(BuildInTabNoDeps, { app: "cow", input: null });
      s.loaded("app", cow)
        .loaded("builder", builder)
        .expect(HtmlLocator.role("alert"))
        .toHaveText("Cow is not built in a tab on this site. With PISCO on your computer, it is.");
    }),
  );
});
