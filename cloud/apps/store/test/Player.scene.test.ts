// SPDX-License-Identifier: GPL-2.0-or-later
// The Player as a person meets it, with the player's messages written out from docs/player.md.
import { assert, describe, it } from "@effect/vitest";
import { Effect, Option } from "effect";
import { HtmlCommand } from "effect/ui/html";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { Locator } from "effect/ui/testing";
import type { CatalogueApp } from "../src/catalogue/app.ts";
import { EnterFullScreen, FollowFullScreen, FollowPlayer, TellPlayer } from "../src/player/browser.ts";
import type { PlayerSays } from "../src/player/messages.ts";
import { decodePlayerSays } from "../src/player/messages.ts";
import { PlayerEvents, PlayerMessage, PlayerNoDeps, WaitForWord, WaitNotice } from "../src/player/Player.ts";
import { cow, maze } from "./fixture.ts";

const button = (name: string) => HtmlLocator.role("button", { name });
const frame = Locator.tag("iframe");
const alert = HtmlLocator.role("alert");
const now = Locator.attr("aria-current", "step");
const bar = Locator.attr("class", "stage__bar");

const hint = Locator.attr("class", "fs-hint");

const ready: PlayerSays = { player: 1, type: "ready" };
const firstFrame: PlayerSays = { player: 1, type: "first-frame", ms: 1640 };

const state = (name: "fetching" | "compiling" | "starting" | "running", bytes: number): PlayerSays => ({
  player: 1,
  type: "state",
  state: name,
  bytes,
});

const open = (app: CatalogueApp, args?: string) =>
  Effect.map(HtmlScene.make(PlayerNoDeps, { app, play: app.play ?? "", args }), (s) =>
    s.expectMount(FollowFullScreen()),
  );

const start = (app: CatalogueApp, args?: string) =>
  Effect.map(open(app, args), (s) =>
    s.click(button(app.type === "game" ? `Play ${app.title}` : `Run ${app.title}`)).mounted(FollowPlayer, ready),
  );

const run = (app: CatalogueApp, args?: string) =>
  Effect.map(start(app, args), (s) =>
    s
      .mounted(FollowPlayer, firstFrame)
      .emitted(PlayerEvents.Started({ firstMs: 1640 }))
      .resolve(HtmlCommand.Focus, { found: true }),
  );

describe("Player", () => {
  it.effect("before the click there is a picture and no frame", () =>
    Effect.gen(function* () {
      const s = yield* open(maze);
      s.expect(frame)
        .toBeAbsent()
        .expect(Locator.tag("video"))
        .toBeAbsent()
        .expect(HtmlLocator.role("img", { name: "Maze, running in PISCO" }))
        .toHaveAttribute("src", "/media/maze/1.0.0/poster.png");
    }),
  );

  it.effect("a click starts it: the steps, then the app with the focus", () =>
    Effect.gen(function* () {
      const s = yield* start(maze);
      s.expect(frame)
        .toHaveAttributes({ src: "/play/1.0.0/?app=maze&needs=webgpu&embed=1&autostart=1", inert: "" })
        .expect(now)
        .toHaveText(/^Getting Maze/)
        .mounted(FollowPlayer, state("fetching", 12_300_000))
        .expect(now)
        .toHaveText("Getting Maze12 MB")
        .mounted(FollowPlayer, state("compiling", 12_300_000))
        .expect(now)
        .toHaveText(/^Preparing its code/)
        .mounted(FollowPlayer, firstFrame)
        .emitted(PlayerEvents.Started({ firstMs: 1640 }))
        .resolve(HtmlCommand.Focus, { found: true })
        .expect(frame)
        .toHaveAttribute("inert", false)
        .expect(now)
        .toBeAbsent()
        .expect(Locator.text("first picture at 1.6 s"))
        .toExist();
    }),
  );

  it.effect("cancelled before its first picture, its frame is gone", () =>
    Effect.gen(function* () {
      const s = yield* start(maze);
      s.click(button("Cancel"))
        .emitted(PlayerEvents.Stopped())
        .resolve(HtmlCommand.Focus, { found: true })
        .expect(frame)
        .toBeAbsent()
        .expect(button("Play Maze"))
        .toExist();
    }),
  );

  it.effect("stopped, its frame stays until what it saved is written", () =>
    Effect.gen(function* () {
      const s = yield* run(maze);
      s.click(button("Stop"))
        .expectExact(TellPlayer.make({ message: { type: "stop" } }))
        .resolve(TellPlayer, undefined)
        .expect(frame)
        .toExist()
        .mounted(FollowPlayer, { player: 1, type: "exit", code: 0, ms: 2000 })
        .expect(bar)
        .toHaveText("Stopping")
        .expect(frame)
        .toExist()
        .mounted(FollowPlayer, ready)
        .emitted(PlayerEvents.Stopped())
        .resolve(HtmlCommand.Focus, { found: true })
        .expect(frame)
        .toBeAbsent();
    }),
  );

  it.effect("started again, it goes through its steps in the same frame", () =>
    Effect.gen(function* () {
      const s = yield* run(cow, "moo");
      s.click(button("Start again"))
        .expectExact(TellPlayer.make({ message: { type: "restart", args: "moo" } }))
        .resolve(TellPlayer, undefined)
        .mounted(FollowPlayer, ready)
        .expect(now)
        .toHaveText(/^Getting Cow/);
    }),
  );

  it.effect("a program gets its words, and says how it ended", () =>
    Effect.gen(function* () {
      const s = yield* run(cow, "moo & moo");
      s.expect(frame)
        .toHaveAttribute("src", "/play/1.0.0/?app=cow&embed=1&autostart=1&args=moo%20%26%20moo")
        .mounted(FollowPlayer, { player: 1, type: "exit", code: 3, ms: 1900 })
        .emitted(PlayerEvents.Exited({ code: 3, ms: 1900 }))
        .expect(bar)
        .toHaveText(/Finished, exit 3.*first line at 1\.6 s, done at 1\.9 s/)
        .expect(frame)
        .toExist();
    }),
  );

  it.effect("a game that ended offers another", () =>
    Effect.gen(function* () {
      const s = yield* run(maze);
      s.mounted(FollowPlayer, { player: 1, type: "exit", code: 0, ms: 252_000 })
        .emitted(PlayerEvents.Exited({ code: 0, ms: 252_000 }))
        .expect(Locator.text("Maze has ended."))
        .toExist()
        .expect(Locator.attr("class", "player-state player-state--middle"))
        .toHaveText(/It ran for 4 min 12 s/)
        .click(button("Play again"))
        .expectMount(FollowPlayer())
        .expect(now)
        .toHaveText(/^Getting Maze/);
    }),
  );

  it.effect("a crash says so, with its line", () =>
    Effect.gen(function* () {
      const s = yield* run(maze);
      s.mounted(FollowPlayer, { player: 1, type: "crash", code: 134, line: "unreachable", report: "…", ms: 9400 })
        .emitted(PlayerEvents.Crashed({ code: 134, line: "unreachable" }))
        .expect(alert)
        .toHaveText(/Maze stopped after 9\.4 s.*unreachable/)
        .expect(bar)
        .toHaveText("Stopped, exit 134");
    }),
  );

  it.effect("without WebGPU it says what is missing, and has the recording", () =>
    Effect.gen(function* () {
      const s = yield* start(maze);
      s.mounted(FollowPlayer, { player: 1, type: "unsupported", what: "webgpu" })
        .emitted(PlayerEvents.Refused({ what: "webgpu" }))
        .expect(alert)
        .toHaveText(/Maze needs WebGPU/)
        .click(button("Watch a recording"))
        .expect(frame)
        .toBeAbsent()
        .expect(Locator.tag("video"))
        .toHaveAttribute("src", "/media/maze/1.0.0/recording.mp4");
    }),
  );

  it.effect("an app with no recording does not offer one", () =>
    Effect.gen(function* () {
      const s = yield* start(cow);
      s.mounted(FollowPlayer, { player: 1, type: "unsupported", what: "isolation" })
        .emitted(PlayerEvents.Refused({ what: "isolation" }))
        .expect(alert)
        .toHaveText(/Cow cannot run in this page/)
        .expect(button("Watch a recording"))
        .toBeAbsent();
    }),
  );

  it.effect("a page that is not the player never answers, and that is said", () =>
    Effect.gen(function* () {
      const s = yield* open(maze);
      s.click(button("Play Maze"))
        .expectMount(FollowPlayer())
        .fire(frame, "load")
        .resolve(WaitForWord, PlayerMessage.ElapsedSilence({ run: 1 }))
        .emitted(PlayerEvents.Refused({ what: "absent" }))
        .expect(alert)
        .toHaveText(/no player beside it/);
    }),
  );

  it.effect("a slow app whose player has answered is not called absent", () =>
    Effect.gen(function* () {
      const s = yield* open(maze);
      s.click(button("Play Maze"))
        .expectMount(FollowPlayer())
        .fire(frame, "load")
        .mounted(FollowPlayer, state("fetching", 1))
        .resolve(WaitForWord, PlayerMessage.ElapsedSilence({ run: 1 }))
        .expect(alert)
        .toBeAbsent();
    }),
  );

  it.effect("Esc held gives the keyboard back to the page", () =>
    Effect.gen(function* () {
      const s = yield* run(maze);
      s.mounted(FollowPlayer, { player: 1, type: "keyboard", captured: true })
        .expect(bar)
        .toHaveText(/Hold Esc/)
        .mounted(FollowPlayer, { player: 1, type: "keyboard", captured: false, why: "esc" })
        .resolve(HtmlCommand.Focus, { found: true })
        .expect(Locator.text("The keyboard is yours again."))
        .toExist()
        .expect(bar)
        .toHaveText(/Click it to give it the keyboard/)
        .resolve(WaitNotice, PlayerMessage.ElapsedNotice({ id: 1 }))
        .expect(Locator.text("The keyboard is yours again."))
        .toBeAbsent();
    }),
  );

  it.effect("full screen: a hint when it has it, a word when the browser refuses", () =>
    Effect.gen(function* () {
      const s = yield* run(maze);
      s.click(button("Full screen"))
        .resolve(EnterFullScreen, PlayerMessage.EndedEnterFullScreen({ entered: false }))
        .expect(Locator.text("This browser did not give it the full screen."))
        .toExist()
        .resolve(WaitNotice, PlayerMessage.ElapsedNotice({ id: 1 }))
        .mounted(FollowFullScreen, true)
        .expect(hint)
        .toExist()
        .mounted(FollowFullScreen, false)
        .expect(hint)
        .toBeAbsent();
    }),
  );
});

describe("Player, started by a page that already had the click", () => {
  it.effect("starts at once, and says how the run went; on this computer, no store's links", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(PlayerNoDeps, { app: cow, play: cow.play ?? "", start: true, place: "computer" });
      s.expectMount(FollowFullScreen())
        .expectMount(FollowPlayer())
        .expect(frame)
        .toHaveAttribute("src", "/play/1.0.0/?app=cow&embed=1&autostart=1")
        .mounted(FollowPlayer, firstFrame)
        .emitted(PlayerEvents.Started({ firstMs: 1640 }))
        .resolve(HtmlCommand.Focus, { found: true })
        .mounted(FollowPlayer, { player: 1, type: "exit", code: 0, ms: 2000 })
        .emitted(PlayerEvents.Exited({ code: 0, ms: 2000 }))
        .expect(bar)
        .toHaveText(/Finished, exit 0/)
        .expect(button("Share"))
        .toBeAbsent();
    }),
  );
});

describe("what the player says", () => {
  it("is taken in version 1 only, and only the messages the store follows", () => {
    assert.isTrue(Option.isSome(decodePlayerSays({ player: 1, type: "exit", code: 0, ms: 12 })));
    assert.isTrue(Option.isNone(decodePlayerSays({ player: 2, type: "exit", code: 0, ms: 12 })));
    assert.isTrue(Option.isNone(decodePlayerSays({ player: 1, type: "size", width: 1, height: 1 })));
    assert.isTrue(Option.isNone(decodePlayerSays("ready")));
  });
});
