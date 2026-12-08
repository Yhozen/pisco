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
import { LibraryMessage, LibraryPageNoDeps, ReadShelf, RemoveApp, SendInstaller } from "../src/pages/Library.ts";
import { FollowDrag } from "../src/file/browser.ts";
import { cow, maze } from "./fixture.ts";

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
