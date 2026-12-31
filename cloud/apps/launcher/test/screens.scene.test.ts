// SPDX-License-Identifier: GPL-2.0-or-later
// The launcher's screens as a person meets them, found by roles and names.
import { describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { Locator } from "effect/ui/testing";
import { Router } from "effect/ui";
import { Player, PlayerEvents } from "@pisco-cloud/store/player/Player";
import { GamePageMessage, GamePageNoDeps, InstallGame } from "../src/pages/GamePage.ts";
import { LibraryNoDeps } from "../src/pages/Library.ts";
import { ShelfUnreadable } from "../src/shelf/ReadShelf.ts";
import { abbey, chapel, inSteam, pyramid, shelf, temple } from "./fixture.ts";

const heading = (name: string) => HtmlLocator.role("heading", { name });
const link = (name: string) => HtmlLocator.role("link", { name });
const button = (name: string) => HtmlLocator.role("button", { name });

const game = (name: string) => Effect.map(HtmlScene.make(GamePageNoDeps, { name }), (s) => s.loaded("shelf", shelf));

describe("Library", () => {
  it.effect("a game on this computer large, with Play; the rest in rows, each saying what getting it takes", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(LibraryNoDeps, {});
      s.loaded("shelf", shelf)
        .expect(heading("Your games"))
        .toExist()
        .expect(Locator.text("1 installed, 5 more to get. They run here, from this computer."))
        .toExist()
        .expect(HtmlLocator.role("region", { name: "On this computer" }))
        .toHaveText(/Maze/)
        .expect(link("Play Maze"))
        .toHaveAttribute("href", "/game/maze?then=play")
        // Each group has fewer than a row's worth: one row, in the order of the first of them.
        .expect(HtmlLocator.role("heading", { level: 2 }))
        .toHaveCount(1)
        .expect(link("Get Paint"))
        .toHaveAttribute("href", "/game/paint")
        .expect(HtmlLocator.role("region", { name: "Get more" }))
        .toHaveText(/Maze 2[\s\S]*Paint[\s\S]*Steam[\s\S]*Castle[\s\S]*Your file[\s\S]*Pyramid/)
        .expect(link("Get Kernel"))
        .toBeAbsent();
    }),
  );

  it.effect("PISCO does not answer: it says so", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(LibraryNoDeps, {});
      s.loadFailed("shelf", new ShelfUnreadable({ message: "gone" }))
        .expect(HtmlLocator.role("alert"))
        .toHaveText(/PISCO did not answer/);
    }),
  );
});

// Of a game in two parts, what Steam has: nothing, or one of them.
const chapelInSteam = (data: "found" | "none") => [
  inSteam("chapel", "data", data),
  inSteam("chapel", "engine", "none"),
];

describe("a game", () => {
  it.effect("its title card, how far it is checked, its controls and devices, and one Play button", () =>
    Effect.gen(function* () {
      const s = yield* game("maze");
      s.expect(heading("Maze"))
        .toExist()
        .expect(HtmlLocator.role("meter", { name: "Checked: Plays" }))
        .toExist()
        .expect(Locator.text("Arrows"))
        .toExist()
        .expect(Locator.text("gamepad"))
        .toExist()
        .expect(button("Play Maze"))
        .toExist()
        .expect(Locator.text("Installed. It starts at once."))
        .toExist();
    }),
  );

  it.effect("Play on an installed game: the player, full window, started; its exit is the end", () =>
    Effect.gen(function* () {
      const s = yield* game("maze");
      s.click(button("Play Maze"))
        .expect(HtmlLocator.role("region", { name: "Maze" }))
        .toExist()
        .expect(button("Play Maze"))
        .toBeAbsent()
        .childEmit(Player, "run-1", PlayerEvents.Started({ firstMs: 2400 }))
        .childEmit(Player, "run-1", PlayerEvents.Exited({ code: 0, ms: 61_000 }))
        .expect(HtmlLocator.role("status"))
        .toHaveText("Maze has ended, exit 0, after 1 min 1 s.")
        .expect(button("Play again"))
        .toExist();
    }),
  );

  it.effect("from its maker: what it downloads, from where, and how big, before anything is fetched", () =>
    Effect.gen(function* () {
      const s = yield* game("paint");
      s.click(button("Play Paint"))
        .expect(HtmlLocator.role("group", { name: "Download it from its maker?" }))
        .toHaveText(/Paint\.exe \(58 MB\)from https:\/\/school\.example\/files\/Paint\.exe/)
        .click(button("No"))
        .expect(button("Play Paint"))
        .toExist();
    }),
  );

  it.effect("installing: the steps as they come, and Cancel", () =>
    Effect.gen(function* () {
      const s = yield* game("maze2");
      s.click(button("Play Maze 2"))
        .expectExact(InstallGame)
        .next(
          InstallGame,
          GamePageMessage.ReceivedInstallEvent({ event: { event: "job", id: "j", app: "maze2", state: "running" } }),
        )
        .next(
          InstallGame,
          GamePageMessage.ReceivedInstallEvent({
            event: { event: "step", step: "fetch", text: "Downloading", url: null, total: 100 },
          }),
        )
        .next(
          InstallGame,
          GamePageMessage.ReceivedInstallEvent({ event: { event: "progress", step: "fetch", bytes: 25, total: 100 } }),
        )
        .expect(HtmlLocator.role("list", { name: "Installing Maze 2" }))
        .toHaveText(/Downloading: now/)
        .expect(HtmlLocator.role("progressbar", { name: "Downloading" }))
        .toHaveAttribute("aria-valuenow", "25")
        .expect(button("Cancel"))
        .toBeDisabled(false)
        .end(InstallGame);
    }),
  );

  it.effect("your file, not in Steam: which file, where to get it, and the command", () =>
    Effect.gen(function* () {
      const s = yield* game("pyramid");
      s.click(button("Play Pyramid"))
        .expect(HtmlLocator.role("group", { name: "It needs your file" }))
        .toHaveText(/pyramid\.binYour dump of the cartridge\./)
        .expect(Locator.text("pisco install pyramid --input rom=<pyramid.bin>"))
        .toExist();
    }),
  );

  it.effect("a PISCO that builds nothing: no Play, but what to run there and then here", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(GamePageNoDeps, { name: "pyramid" });
      s.loaded("shelf", [{ app: pyramid, installed: null, steam: [], elsewhere: true }])
        .expect(button("Play Pyramid"))
        .toBeAbsent()
        .expect(HtmlLocator.role("group", { name: "It is built on another computer" }))
        .toHaveText(
          /pisco install pyramid --input rom=<pyramid\.bin>.*pisco install \\\\wsl\.localhost\\<distribution>\\home\\<you>\\\.pisco\\apps\\pyramid/,
        );
    }),
  );

  it.effect("one of two parts in Steam: the page says so before Play, and then names the missing part only", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(GamePageNoDeps, { name: "temple" });
      const steam = [inSteam("temple", "data", "found"), inSteam("temple", "engine", "without")];
      s.loaded("shelf", [{ app: temple, installed: null, steam }])
        .expect(Locator.text("Steam has a part of it on this computer. The rest is still to get."))
        .toExist()
        .click(button("Play Temple"))
        .expect(HtmlLocator.role("list", { name: "Still to get" }))
        .toHaveText(
          /^binIts Windows program, the folder bin\. shop\.exampleSteam’s console \(steam:\/\/open\/console\) downloads it with this line:download_depot 7 72 5$/,
        )
        .expect(
          Locator.text("Steam has the rest of it on this computer. Once this is there too, go back", { exact: false }),
        )
        .toExist()
        // There is no file to give in a terminal.
        .expect(Locator.text("pisco install temple", { exact: false }))
        .toBeAbsent();
    }),
  );

  it.effect("a game Steam does not have here: install it there, or its console's line where Steam does not", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(GamePageNoDeps, { name: "pyramid" });
      s.loaded("shelf", [{ app: pyramid, installed: null, steam: [inSteam("pyramid", "rom", "none")] }])
        .click(button("Play Pyramid"))
        .expect(HtmlLocator.role("list", { name: "Still to get" }))
        .toHaveText(/Install it in Steam\. Where Steam does not[\s\S]*download_depot 7 72 5/)
        .expect(Locator.text("Steam has the rest of it", { exact: false }))
        .toBeAbsent();
    }),
  );

  it.effect("a part of Steam's and a file of the person's both missing: Steam alone is not said to be enough", () =>
    Effect.gen(function* () {
      for (const data of ["none", "found"] as const) {
        const s = yield* HtmlScene.make(GamePageNoDeps, { name: "chapel" });

        s.loaded("shelf", [{ app: chapel, installed: null, steam: chapelInSteam(data) }])
          .click(button("Play Chapel"))
          .expect(HtmlLocator.role("list", { name: "Still to get" }))
          .toHaveText(/Install it in Steam\.[\s\S]*redist/)
          .expect(Locator.text("go back and press Play", { exact: false }))
          .toBeAbsent()
          .expect(Locator.text("Then, in a terminal, with the path of your file.", { exact: false }))
          .toExist()
          .expect(Locator.text("pisco install chapel", { exact: false }))
          .toExist();
      }
    }),
  );

  it.effect("in Steam, with a file from its maker: the page says it asks, and asks for that file only", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(GamePageNoDeps, { name: "abbey" });
      const steam = [inSteam("abbey", "data", "found"), inSteam("abbey", "engine", "found")];
      s.loaded("shelf", [{ app: abbey, installed: null, steam }])
        .expect(
          Locator.text("Its files are in your Steam library. PISCO asks before it downloads the rest", {
            exact: false,
          }),
        )
        .toExist()
        .click(button("Play Abbey"))
        .expect(HtmlLocator.role("group", { name: "Download what it needs?" }))
        .toHaveText(
          /^Download what Abbey needs\?[\s\S]*runtime\.exe \(6\.5 MB\)from https:\/\/runtime\.example\/runtime\.exe/,
        )
        .expect(button("Yes, download and build it"))
        .toExist();
    }),
  );

  it.effect("in the controller mode: B (Esc) goes back to the row", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(GamePageNoDeps, { name: "maze", tv: true });
      s.loaded("shelf", shelf)
        .expect(button("Play Maze"))
        .toExist()
        .expect(link("Back to your games"))
        .toBeAbsent()
        .fireDocument("keydown", { key: "Escape" })
        .expectExact(Router.Push)
        .resolve(Router.Push, "navigated");
    }),
  );

  it.effect("a name the catalogue does not have as a game", () =>
    Effect.gen(function* () {
      const s = yield* game("nothing");
      s.expect(heading("Not a game PISCO knows")).toExist().expect(link("Back to your games")).toExist();
    }),
  );
});
