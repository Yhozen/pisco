// SPDX-License-Identifier: GPL-2.0-or-later
// The library on a person's computer (S5): what PISCO has, an installer dropped and built, an app removed; and the
// same address on the web, which says where the library is.
import { describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { Router } from "effect/ui";
import { HtmlFiles } from "effect/ui/html";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { Locator } from "effect/ui/testing";
import type { InstalledApp, Job, Space } from "@pisco-cloud/local/Local";
import {
  BuiltHereMessage,
  BuiltHereNoDeps,
  FreeCompiler,
  LibraryMessage,
  LibraryPageNoDeps,
  ReadBuiltHere,
  ReadShelf,
  RemoveApp,
  RemoveBuilt,
  SendInstaller,
} from "../src/pages/Library.ts";
import { FollowDrag } from "../src/file/browser.ts";
import type { BuiltApp } from "@pisco-cloud/local/kept";
import { removeLater } from "@pisco-cloud/local/TabBuild";
import { apps, cow, maze, paint } from "./fixture.ts";

const space: Space = { apps: 50e6, compiler: 600e6, cache: 80e6, inputs: 27e6, saves: 1e6, home: "/Users/a/.pisco" };

const installed: ReadonlyArray<InstalledApp> = [
  { name: "maze", bytes: 31e6, source: "official", saves: true, play: "/play/0.3.0/?app=maze", catalogue: maze },
  { name: "cow", bytes: 9e6, source: "built", play: "/play/0.3.0/?app=cow", catalogue: cow },
];

const running: ReadonlyArray<Job> = [{ id: "j1", app: "paint", state: "running" }];

const read = (jobs: ReadonlyArray<Job>) => LibraryMessage.ReadLibrary({ apps: installed, space, jobs });

describe("Library", () => {
  it.effect("what PISCO has: games and programs apart, each with its button; what builds, with Watch; the space", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(LibraryPageNoDeps, {});
      s.mounted(ReadShelf, read(running))
        .expectMount(FollowDrag())
        .expect(HtmlLocator.role("heading", { name: "Your library" }))
        .toExist()
        .expect(Locator.text("2 apps, 40 MB. Served by PISCO from this computer: they run without the internet."))
        .toExist()
        .expect(HtmlLocator.role("link", { name: "Play Maze" }))
        .toHaveAttribute("href", "/play/0.3.0/?app=maze")
        .expect(HtmlLocator.role("link", { name: "Run Cow" }))
        .toExist()
        .expect(HtmlLocator.role("link", { name: "Watch" }))
        .toHaveAttribute("href", "/build?job=j1&app=paint")
        .expect(Locator.text("758 MB"))
        .toExist()
        .expect(Locator.text("/Users/a/.pisco"))
        .toExist();
    }),
  );

  it.effect("an installer dropped: sent to PISCO, and its build followed on the build page", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(LibraryPageNoDeps, {});
      const file = new File(["MZ"], "narbacular_drop_setup.exe");
      s.mounted(ReadShelf, read([]))
        .expectMount(FollowDrag())
        .click(HtmlLocator.role("button", { name: "choose one" }))
        .resolve(HtmlFiles.Pick, { opened: true, files: [file] })
        .expect(HtmlLocator.role("status"))
        .toHaveText(/Giving narbacular_drop_setup\.exe/)
        .expectExact(SendInstaller)
        .resolve(SendInstaller, LibraryMessage.StartedBuild({ job: "j2", app: "narbacular-drop" }))
        .expectExact(Router.Push)
        .resolve(Router.Push, "navigated");
    }),
  );

  it.effect("a file no recipe names: said, and nothing started", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(LibraryPageNoDeps, {});
      s.mounted(ReadShelf, read([]))
        .expectMount(FollowDrag())
        .click(HtmlLocator.role("button", { name: "choose one" }))
        .resolve(HtmlFiles.Pick, { opened: true, files: [new File(["x"], "holiday.jpg")] })
        .resolve(
          SendInstaller,
          LibraryMessage.FoundUnknownFile({ name: "holiday.jpg", size: 1, sha256: "abcdef0123456789" }),
        )
        .expect(HtmlLocator.role("status"))
        .toHaveText(/holiday\.jpg, 1 KB, is not a file any recipe names/);
    }),
  );

  it.effect("Remove asks first, and says the saves are kept", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(LibraryPageNoDeps, {});
      s.mounted(ReadShelf, read([]))
        .expectMount(FollowDrag())
        .click(HtmlLocator.role("button", { name: "Remove Maze" }))
        .expect(HtmlLocator.role("group", { name: "Remove Maze?" }))
        .toHaveText(/Its saves are kept/)
        .click(HtmlLocator.role("button", { name: "Remove" }))
        .expectExact(RemoveApp.make({ name: "maze" }))
        .resolve(RemoveApp, LibraryMessage.EndedRemove({ message: null }));
    }),
  );

  it.effect("on the web: no PISCO behind the page; it says where the library is, and stops asking", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(LibraryPageNoDeps, {});
      // The page that shows Away mounts nothing: the end check would fail on a mount left unanswered.
      s.mounted(ReadShelf, LibraryMessage.FoundNoPisco())
        .expect(HtmlLocator.role("heading", { name: "Your library is on your computer" }))
        .toExist()
        .expect(HtmlLocator.role("link", { name: "Get PISCO" }))
        .toHaveAttribute("href", "/get");
    }),
  );
});

// On the web: the apps built in this browser (S6), above the card that says where the computer's library is.
const built: ReadonlyArray<BuiltApp> = [
  { app: "paint", version: "0.3.0", bytes: 51_600_000, own: 40_000_000, play: "/play/0.3.0/?app=paint&from=opfs" },
];

const tabSpace = { apps: 51_600_000, compiler: 98_400_000, cache: 30_000_000, inputs: 58_215_165 };

describe("Library, built in this browser", () => {
  it.effect("each app with Play from this browser and Remove, and the space the builder keeps", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(BuiltHereNoDeps, {});
      s.loaded("apps", apps)
        .mounted(ReadBuiltHere, BuiltHereMessage.ReadBuilt({ apps: built, space: tabSpace }))
        .expect(HtmlLocator.role("heading", { name: /Built in this browser/ }))
        .toExist()
        .expect(HtmlLocator.role("link", { name: "Play Paint" }))
        .toHaveAttribute("href", "/play/0.3.0/?app=paint&from=opfs")
        .expect(
          Locator.text(
            "This browser keeps 238 MB for building here: the apps 52 MB, the compiler 98 MB, what a build keeps to go faster 30 MB, your files 58 MB.",
          ),
        )
        .toExist();
    }),
  );

  it.effect("Remove asks first, says what it gives back, and reads the browser again", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(BuiltHereNoDeps, {});
      s.loaded("apps", [paint])
        .mounted(ReadBuiltHere, BuiltHereMessage.ReadBuilt({ apps: built, space: tabSpace }))
        .click(HtmlLocator.role("button", { name: "Remove Paint" }))
        .expect(HtmlLocator.role("group", { name: "Remove Paint?" }))
        .toHaveText(/It gives back 40 MB; its saves are kept\./)
        .click(HtmlLocator.role("button", { name: "Remove" }))
        .expectExact(RemoveBuilt.make({ which: { app: "paint", version: "0.3.0" }, name: "Paint" }))
        .resolve(RemoveBuilt, BuiltHereMessage.EndedRemove({ name: "Paint", bytes: 39_000_000 }))
        .expectMount(ReadBuiltHere({ read: 1 }))
        .expect(HtmlLocator.role("status"))
        .toHaveText("Paint is removed: 39 MB given back. Its saves are kept.")
        .mounted(ReadBuiltHere, BuiltHereMessage.ReadBuilt({ apps: [], space: { ...tabSpace, apps: 0 } }))
        .expect(Locator.text("No app is built in this browser now."))
        .toExist();
    }),
  );

  it.effect("a removal while a build runs: refused, and said", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(BuiltHereNoDeps, {});
      s.loaded("apps", [paint])
        .mounted(ReadBuiltHere, BuiltHereMessage.ReadBuilt({ apps: built, space: tabSpace }))
        .click(HtmlLocator.role("button", { name: "Remove Paint" }))
        .click(HtmlLocator.role("button", { name: "Remove" }))
        .resolve(RemoveBuilt, BuiltHereMessage.FailedRemove({ message: removeLater }))
        .expect(HtmlLocator.role("alert"))
        .toHaveText(removeLater)
        .expect(HtmlLocator.role("link", { name: "Play Paint" }))
        .toExist();
    }),
  );

  it.effect("the compiler and its cache can be freed, with no app left", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(BuiltHereNoDeps, {});
      s.loaded("apps", apps)
        .mounted(ReadBuiltHere, BuiltHereMessage.ReadBuilt({ apps: [], space: { ...tabSpace, apps: 0, inputs: 0 } }))
        .click(HtmlLocator.role("button", { name: "Free 128 MB: the compiler and its cache" }))
        .expectExact(FreeCompiler.make())
        .resolve(FreeCompiler, BuiltHereMessage.EndedFree())
        .expectMount(ReadBuiltHere({ read: 1 }))
        .mounted(
          ReadBuiltHere,
          BuiltHereMessage.ReadBuilt({ apps: [], space: { apps: 0, compiler: 0, cache: 0, inputs: 0 } }),
        )
        .expect(HtmlLocator.role("heading"))
        .toHaveCount(0);
    }),
  );

  it.effect("nothing built here, or a browser that cannot build: nothing is shown", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(BuiltHereNoDeps, {});
      s.loaded("apps", apps)
        .mounted(ReadBuiltHere, BuiltHereMessage.FoundNothingBuilt())
        .expect(HtmlLocator.role("heading"))
        .toHaveCount(0);
    }),
  );
});
