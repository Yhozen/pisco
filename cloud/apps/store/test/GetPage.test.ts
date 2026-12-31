// SPDX-License-Identifier: GPL-2.0-or-later
// "Get PISCO" as the build makes it, and its tabs.
import { assert, describe, it } from "@effect/vitest";
import { Effect, Layer } from "effect";
import { HtmlServer } from "effect/ui/html";
import { HtmlLocator, HtmlPlay } from "effect/ui/html/testing";
import { Locator, TestHost } from "effect/ui/testing";
import { GetPage, systemOfPlatform } from "../src/pages/Get.ts";
import type { Release } from "../src/release/release.ts";
import { CatalogueFixture } from "./fixture.ts";

const old: Release = { version: "0.2.0", bytes: { mac: 3_715_752, linux: 3_960_775, windows: null } };
const next: Release = { ...old, version: "0.3.0" };
const both: Release = { version: "0.6.0", bytes: { ...old.bytes, windows: 12_007_540 } };

const lines = (release: Release | null, app?: string) =>
  HtmlServer.renderToHtml(GetPage, { app, release }, { static: true }).pipe(
    Effect.provide(CatalogueFixture),
    Effect.map(({ html }) => ({
      html,
      commands: [...html.matchAll(/<code[^>]*tabindex="0"[^>]*>(.*?)<\/code>/g)].map(([, line]) => line),
    })),
  );

const install = "curl -fsSL https://github.com/Yhozen/pisco/releases/latest/download/install.sh | sh";
const path = "export PATH=&quot;$HOME/.pisco/bin:$PATH&quot;";

describe("the page that installs PISCO", () => {
  it.effect("has the release's own line and size, with no script", () =>
    Effect.gen(function* () {
      const page = yield* lines(old);
      assert.deepStrictEqual(
        page.commands.map((line) => line?.replaceAll('"', "&quot;")),
        [install, path, "pisco search"],
      );
      assert.include(page.html, "It downloads PISCO 0.2.0 for Apple silicon or Intel (3.7 MB)");
      assert.notInclude(page.html, "To get ");
    }),
  );

  it.effect("for an app, has that app's lines, and only those the release understands", () =>
    Effect.gen(function* () {
      const cow = yield* lines(old, "cow");
      assert.deepStrictEqual(cow.commands.slice(2), ["pisco install cow", "pisco run cow"]);

      const maze = yield* lines(old, "maze");
      assert.deepStrictEqual(maze.commands.slice(2), ["pisco install maze"]);
      assert.include(maze.html, "cannot show it on the screen");

      const later = yield* lines(next, "maze");
      assert.deepStrictEqual(later.commands.slice(2), ["pisco install maze", "pisco open maze"]);
    }),
  );

  it.effect("says what the person came for, and passes over an app nobody can install", () =>
    Effect.gen(function* () {
      const paint = yield* lines(next, "paint");
      assert.include(paint.html, "To get Paint, install PISCO first.");
      assert.include(paint.html, "Paint is downloaded from The School and built here: about 12 minutes, once.");

      for (const name of ["kernel", "nothing"]) {
        const page = yield* lines(next, name);
        assert.notInclude(page.html, "To get ");
        assert.strictEqual(page.commands[2], "pisco search");
      }
    }),
  );

  it.effect("without a release it shows no line to install one", () =>
    Effect.gen(function* () {
      const page = yield* lines(null);
      assert.notInclude(page.html, "curl -fsSL");
      assert.include(page.html, "docs/images.md#installing-pisco");
    }),
  );

  // The page as a person on Windows sees it, for the app they came for.
  const onWindows = Effect.fnUntraced(function* (app?: string) {
    const play = yield* HtmlPlay.make(GetPage, { app, release: both });
    yield* play.click(HtmlLocator.role("tab", { name: "Windows" }));

    return { play, panel: play.expect(HtmlLocator.role("tabpanel")) };
  });

  it.effect("on Windows, has the line for PowerShell and the size of that kit", () =>
    Effect.gen(function* () {
      const { panel, play } = yield* onWindows();
      yield* panel.toHaveText(/releases\/latest\/download\/install\.ps1 \| iex/);
      yield* panel.toHaveText(/PISCO 0\.6\.0 for x86-64 \(12 MB\)/);
      yield* panel.toHaveText(/\$env:PATH = "\$HOME\\\.pisco\\bin;\$env:PATH"/);
      yield* play.expect(HtmlLocator.role("heading", { name: "Open PISCO Play" })).toExist();
      yield* play.expect(HtmlLocator.role("heading", { name: "Not yet" })).toBeAbsent();
      yield* play.expect(Locator.text("install.sh", { exact: false })).toBeAbsent();
    }).pipe(Effect.provide(Layer.mergeAll(TestHost.layer(), CatalogueFixture))),
  );

  it.effect("on Windows, an app of ours is fetched there", () =>
    Effect.gen(function* () {
      const { panel, play } = yield* onWindows("cow");
      yield* panel.toHaveText(/pisco install cow.*pisco open cow/s);
      yield* play.expect(Locator.text("WSL", { exact: false })).toBeAbsent();
    }).pipe(Effect.provide(Layer.mergeAll(TestHost.layer(), CatalogueFixture))),
  );

  it.effect("on Windows, an app that is built is built in WSL and brought over", () =>
    Effect.gen(function* () {
      const { panel, play } = yield* onWindows("paint");
      yield* play.expect(HtmlLocator.role("heading", { name: "Build Paint in WSL" })).toExist();
      yield* play.expect(Locator.text("Then Paint is built in WSL and brought to Windows.")).toExist();
      yield* play.expect(Locator.text("built here", { exact: false })).toBeAbsent();
      yield* panel.toHaveText(
        /pisco install paint.*\\\\wsl\.localhost\\<distribution>\\home\\<you>\\\.pisco\\apps\\paint.*pisco open paint/s,
      );
    }).pipe(Effect.provide(Layer.mergeAll(TestHost.layer(), CatalogueFixture))),
  );

  it("knows the computer by its platform", () => {
    assert.deepStrictEqual(["MacIntel", "Win32", "Linux x86_64", "iPhone", ""].map(systemOfPlatform), [
      "mac",
      "windows",
      "linux",
      "mac",
      "mac",
    ]);
  });

  it.effect("another computer is a tab away", () =>
    Effect.gen(function* () {
      const play = yield* HtmlPlay.make(GetPage, { release: old });
      yield* play.click(HtmlLocator.role("tab", { name: "Linux" }));
      yield* play.expect(HtmlLocator.role("tabpanel")).toHaveText(/x86-64 or arm64 \(4\.0 MB\)/);
      yield* play.click(HtmlLocator.role("tab", { name: "Windows" }));
      yield* play.expect(HtmlLocator.role("heading", { name: "Not yet" })).toExist();
      yield* play.expect(Locator.text("In a terminal", { exact: false })).toBeAbsent();
    }).pipe(Effect.provide(Layer.mergeAll(TestHost.layer(), CatalogueFixture))),
  );
});
