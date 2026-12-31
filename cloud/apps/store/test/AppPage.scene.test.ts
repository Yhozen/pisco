// SPDX-License-Identifier: GPL-2.0-or-later
import { describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { Locator } from "effect/ui/testing";
import type { CatalogueApp } from "../src/catalogue/app.ts";
import { NoSuchApp } from "../src/catalogue/Catalogue.ts";
import { AppPageNoDeps } from "../src/pages/AppPage.ts";
import { cow, kernel, maze, paint, pyramid } from "./fixture.ts";

const open = (app: CatalogueApp) =>
  Effect.map(HtmlScene.make(AppPageNoDeps, { name: app.name }), (s) => s.loaded("app", app));

// A part of a copy that Steam ships: a folder of its app 7.
const part = (id: string, file: string) =>
  pyramid.inputs.map((input) => ({ ...input, id, file, kind: "folder" as const, steam: { app: 7, path: file } }));

const heading = (name: string) => HtmlLocator.role("heading", { name });
const link = (name: string) => HtmlLocator.role("link", { name });

describe("AppPage", () => {
  it.effect("an app that runs here: the catalogue's megabytes, and how far it is checked", () =>
    Effect.gen(function* () {
      const s = yield* open(maze);
      s.expect(heading("Play it here"))
        .toExist()
        .expect(Locator.text("Sent compressed, the download is 11 MB."))
        .toExist()
        .expect(HtmlLocator.role("meter"))
        .toHaveCount(2);
    }),
  );

  it.effect("a number the catalogue does not have is not on the page", () =>
    Effect.gen(function* () {
      const s = yield* open(cow);
      s.expect(heading("Run it here"))
        .toExist()
        .expect(Locator.text("Download", { exact: false }))
        .toBeAbsent();
    }),
  );

  it.effect("a free download: whose it is, its size, and how long it takes to build", () =>
    Effect.gen(function* () {
      const s = yield* open(paint);
      s.expect(heading("Free from The School"))
        .toExist()
        .expect(Locator.text("58 MB"))
        .toExist()
        .expect(Locator.text("~12 min"))
        .toExist()
        .expect(link("at school.example"))
        .toHaveAttribute("href", "https://school.example/paint");
    }),
  );

  it.effect("your copy: the file it needs and where a person has it from", () =>
    Effect.gen(function* () {
      const s = yield* open(pyramid);
      s.expect(heading("Needs your copy"))
        .toExist()
        .expect(Locator.text("Your dump of the cartridge."))
        .toExist()
        .expect(link("Atari 2600"))
        .toHaveAttribute("href", "/apps?system=a2600");
    }),
  );

  it.effect("your copy: a file it can name can be checked, and one it cannot is not offered", () =>
    Effect.gen(function* () {
      const without = yield* open(pyramid);
      without.expect(link("Check your file")).toBeAbsent();

      const inputs = pyramid.inputs.map((input) => ({ ...input, sha256: ["ab".repeat(32)] }));
      const s = yield* open({ ...pyramid, inputs });
      s.expect(link("Check your file")).toHaveAttribute("href", "/check");
    }),
  );

  it.effect("your copy from Steam: found there by PISCO, and the link that installs it in Steam", () =>
    Effect.gen(function* () {
      const without = yield* open(pyramid);
      without.expect(link("Install it in Steam")).toBeAbsent();

      const inputs = pyramid.inputs.map((input) => ({ ...input, steam: { app: 1_812_390, path: "DF/DAGGER" } }));
      const s = yield* open({ ...pyramid, inputs });
      s.expect(
        Locator.text("In your Steam library, PISCO finds it by itself: no folder to point it to.", { exact: false }),
      )
        .toExist()
        .expect(link("Install it in Steam"))
        .toHaveAttribute("href", "steam://install/1812390");
    }),
  );

  it.effect("your copy from Steam in two parts: one copy, said once, with what each part is", () =>
    Effect.gen(function* () {
      const page = "https://shop.example/temple";

      const s = yield* open({
        ...pyramid,
        inputs: [...part("data", "Temple"), ...part("engine", "windows-program")],
        get: { data: { how: "your own copy, installed by Steam", page }, engine: { how: "its Windows program", page } },
      });

      s.expect(Locator.text("Temple"))
        .toExist()
        // In the facts, which name every input, and not as a second thing to have.
        .expect(Locator.text("windows-program", { exact: false }))
        .toHaveCount(1)
        .expect(Locator.text("Its Windows program."))
        .toExist()
        .expect(link("See shop.example"))
        .toHaveCount(1)
        .expect(link("Install it in Steam"))
        .toHaveCount(1)
        .expect(link("Install it in Steam"))
        .toHaveAttribute("href", "steam://install/7");
    }),
  );

  it.effect("not ready: says so, and nobody has checked it", () =>
    Effect.gen(function* () {
      const s = yield* open(kernel);
      s.expect(heading("Not ready for everyone yet"))
        .toExist()
        .expect(heading("What it can do"))
        .toBeAbsent()
        .expect(Locator.text("Nobody has checked it yet."))
        .toExist()
        .expect(HtmlLocator.role("meter"))
        .toBeAbsent();
    }),
  );

  it.effect("a name the catalogue does not have", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(AppPageNoDeps, { name: "gone" });
      s.loadFailed("app", new NoSuchApp({ name: "gone" }))
        .expect(heading("Nothing at this address"))
        .toExist();
    }),
  );
});
