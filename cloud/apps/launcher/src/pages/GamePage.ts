// SPDX-License-Identifier: GPL-2.0-or-later
// A game (docs/design/launcher/: A's page for a mouse, B's with `tv` for a controller): its title card, what it is,
// how far it is checked, its controls, and one Play button that does whatever the game needs first (the chain,
// ../play/chain.ts), then gives it the window.
import { Array as Arr, Effect, Layer, Option, Schema, Stream } from "effect";
import { AsyncResult } from "effect/reactivity";
import type { View } from "effect/ui";
import { Command, Component, Head, Router, UiSchema } from "effect/ui";
import { Html, HtmlSubscription } from "effect/ui/html";
import { BuildProgress } from "@pisco-cloud/local/BuildProgress";
import type { BuildSteps } from "@pisco-cloud/local/BuildSteps";
import { ended, step } from "@pisco-cloud/local/BuildSteps";
import { InstallEvent } from "@pisco-cloud/local/events";
import type { SteamApp } from "@pisco-cloud/local/Local";
import { Local, RunEvent } from "@pisco-cloud/local/Local";
import type { CatalogueApp } from "@pisco-cloud/store/catalogue/app";
import { mb, sentence, took } from "@pisco-cloud/store/catalogue/words";
import { CommandLine } from "@pisco-cloud/store/components/CopyButton";
import { Player } from "@pisco-cloud/store/player/Player";
import { Hint, Level, System } from "../components/marks.ts";
import { TitleCard } from "../components/TitleCard.ts";
import { moveOrPress, padSubscription } from "../pad/Pads.ts";
import { PadAction } from "../pad/pad.ts";
import { afterYes, FirstStep, firstStep, hasPad, isPlaying, Play } from "../play/chain.ts";
import { LauncherRoute } from "../routes.ts";
import { ReadShelf } from "../shelf/ReadShelf.ts";
import type { Game } from "../shelf/shelf.ts";
import { fromMakers, hasPart, missing } from "../shelf/shelf.ts";

export const GamePageMessage = UiSchema.TaggedEnum({
  LoadedShelf: {},
  ClickedPlay: {},
  ClickedStart: { id: Schema.String },
  ClickedYes: {},
  ClickedNo: {},
  ClickedCancel: {},
  ClickedDone: {},
  ReceivedInstallEvent: { event: InstallEvent },
  FailedInstall: { message: Schema.String },
  EndedInstall: {},
  SucceededFindPlay: { play: Schema.NullOr(Schema.String), window: Schema.Boolean },
  FailedFindPlay: { message: Schema.String },
  StartedPlayer: { firstMs: Schema.Number },
  ExitedPlayer: { code: Schema.Number, ms: Schema.Number },
  CrashedPlayer: { code: Schema.Number, line: Schema.String },
  RefusedPlayer: { what: Schema.Literals(["isolation", "webgpu", "jspi", "start", "absent"]) },
  StoppedPlayer: {},
  ReceivedRunEvent: { event: RunEvent },
  FailedRun: { message: Schema.String },
  EndedRun: {},
  PressedPad: { action: PadAction },
});

export type GamePageMessage = typeof GamePageMessage.Type;

// The install, as it goes: each event, then its end. A failure to reach PISCO is a message too.
export class InstallGame extends Command.Service<InstallGame>()("launcher/InstallGame", {
  args: { app: Schema.String, fetch: Schema.Boolean },
  success: GamePageMessage,
  stream: true,
}) {
  static readonly layer = this.toLayer(
    Effect.map(
      Local,
      (local) =>
        ({ app, fetch }) =>
          local.install({ app, fetch }).pipe(
            Stream.map((event) => GamePageMessage.ReceivedInstallEvent({ event })),
            Stream.concat(Stream.succeed(GamePageMessage.EndedInstall())),
            Stream.catch((error) => Stream.succeed(GamePageMessage.FailedInstall({ message: error.message }))),
          ),
    ),
  );
}

// Asked to stop: the install's own events say when it has.
export class CancelJob extends Command.Service<CancelJob>()("launcher/CancelJob", { args: { job: Schema.String } }) {
  static readonly layer = this.toLayer(
    Effect.map(
      Local,
      (local) =>
        ({ job }) =>
          Effect.ignore(local.cancel(job)),
    ),
  );
}

// What Steam has may have changed since the shelf was read: read it again.
export class LookAgain extends Command.Service<LookAgain>()("launcher/LookAgain", { invalidates: () => [ReadShelf] }) {
  static readonly layer = this.toLayer(() => Effect.void);
}

// The player's address for an app just installed.
export class FindPlay extends Command.Service<FindPlay>()("launcher/FindPlay", {
  args: { name: Schema.String },
  success: GamePageMessage,
}) {
  static readonly layer = this.toLayer(
    Effect.map(
      Local,
      (local) =>
        ({ name }) =>
          local.apps.pipe(
            Effect.map((apps) =>
              Option.match(
                Arr.findFirst(apps, (app) => app.name === name && (app.window === true || app.play !== undefined)),
                {
                  onNone: () =>
                    GamePageMessage.FailedFindPlay({ message: `PISCO does not list ${name} as installed.` }),
                  onSome: (app) =>
                    GamePageMessage.SucceededFindPlay({ play: app.play ?? null, window: app.window === true }),
                },
              ),
            ),
            Effect.catch((error) => Effect.succeed(GamePageMessage.FailedFindPlay({ message: error.message }))),
          ),
    ),
  );
}

// The game in a window of its own, for as long as it runs.
export class OpenWindow extends Command.Service<OpenWindow>()("launcher/OpenWindow", {
  args: { name: Schema.String },
  success: GamePageMessage,
  stream: true,
}) {
  static readonly layer = this.toLayer(
    Effect.map(
      Local,
      (local) =>
        ({ name }) =>
          local.run(name).pipe(
            Stream.map((event) => GamePageMessage.ReceivedRunEvent({ event })),
            Stream.concat(Stream.succeed(GamePageMessage.EndedRun())),
            Stream.catch((error) => Stream.succeed(GamePageMessage.FailedRun({ message: error.message }))),
          ),
    ),
  );
}

const refusals = {
  webgpu: "This window cannot draw it: it has no WebGPU.",
  isolation: "This window cannot share memory between threads: it was not served by PISCO.",
  jspi: "This window’s browser is too old for it.",
  start: "This window’s browser, or this computer’s graphics card, cannot play it that way. Play starts it as usual.",
  absent: "The player did not answer.",
} as const;

const whatYouHave = (game: Game) => {
  if (missing(game).length > 0) {
    return hasPart(game)
      ? "Steam has a part of it on this computer. The rest is still to get."
      : "Built from a copy you have.";
  }

  return fromMakers(game).length > 0
    ? "Its files are in your Steam library. PISCO asks before it downloads the rest, then builds it here, once."
    : "Its files are in your Steam library: PISCO builds it from them, once.";
};

// What Play will do, in a line under it.
const whatPlayDoes = (game: Game) => {
  if (game.installed !== null) {
    return game.installed.window ? "Installed. It opens in a window of its own." : "Installed. It starts at once.";
  }

  const sizes = {
    pull:
      game.app.download === null
        ? "Built by us: a click fetches it."
        : `Built by us: a click fetches ${mb(game.app.download.bytes)}.`,
    publisher: `Free from ${game.app.publisher ?? game.app.maker}: PISCO asks you, downloads it and builds it here, once.`,
    yours: whatYouHave(game),
    checkout: "Built only from PISCO’s source for now.",
  };

  return sizes[game.app.needs];
};

const gameOf = (shelf: AsyncResult.AsyncResult<ReadonlyArray<Game>, unknown>, name: string): Game | null =>
  AsyncResult.isSuccess(shelf) ? (shelf.value.find((game) => game.app.name === name) ?? null) : null;

export const GamePageNoDeps = Html.component({
  name: "GamePage",
  props: Schema.Struct({
    name: Schema.String,
    then: Schema.optional(Schema.Literal("play")),
    // the controller mode's look; B goes back to its row
    tv: Schema.optional(Schema.Boolean),
  }),
  model: Schema.Struct({
    play: Play,
    runs: Schema.Number,
    // Whether `then=play` was acted on: once, not on each reading of the shelf.
    asked: Schema.Boolean,
    notice: Schema.NullOr(Schema.String),
  }),
  message: GamePageMessage,
  queries: {
    shelf: { query: ReadShelf, args: () => ({}), onChange: () => GamePageMessage.LoadedShelf() },
  },
}).make({
  init: () => ({ play: Play.Idle(), runs: 0, asked: false, notice: null }),
  update: ($, message) => {
    const { model, props } = $;
    const game = gameOf($.queries.shelf, props.name);

    const start = (play: string) => {
      const run = model.runs + 1;

      return $.evolve({ play: Play.Starting({ play, run }), runs: run, notice: null });
    };

    const open = () => $.evolve({ play: Play.Window(), notice: null }).run(OpenWindow.make({ name: props.name }));

    const install = (fetch: boolean, build: BuildSteps) =>
      $.evolve({ play: Play.Installing({ build, fetch, stopping: false }), notice: null }).run(
        InstallGame.make({ app: props.name, fetch }),
      );

    const begin = () => {
      if (game === null) {
        return $;
      }

      return FirstStep.match(firstStep(game), {
        Start: ({ play }) => start(play),
        Open: open,
        Ask: () => $.evolve({ play: Play.Consent(), notice: null }),
        Install: ({ build, fetch }) => install(fetch, build),
        Tell: ({ play }) => $.evolve({ play, notice: null }),
      });
    };

    const toLibrary = () =>
      $.run(
        Router.push(LauncherRoute, props.tv === true ? LauncherRoute.Tv({}) : LauncherRoute.Library({})).pipe(
          Command.asNoop,
        ),
      );

    const installing = Play.is("Installing")(model.play) ? model.play : null;

    return GamePageMessage.match(message, {
      // `then=play`: the click was made elsewhere (a pisco:// link, the store), once the game is known.
      LoadedShelf: () => {
        // What was missing is here now.
        if (Play.is("NeedsFile")(model.play) && game !== null && missing(game).length === 0) {
          return $.evolve({ play: Play.Idle() });
        }

        if (props.then !== "play" || model.asked || game === null || !Play.is("Idle")(model.play)) {
          return $;
        }

        return begin()
          .evolve({ asked: true })
          .run(
            Router.replace(
              LauncherRoute,
              LauncherRoute.Game({ params: { name: props.name }, search: props.tv === true ? { mode: "tv" } : {} }),
            ).pipe(Command.asNoop),
          );
      },
      ClickedPlay: () =>
        Play.is("Ended")(model.play)
          ? start(model.play.play)
          : Play.isAnyOf(["Idle", "Failed"])(model.play)
            ? begin()
            : $,
      // Another way to start it: the player's address says which.
      ClickedStart: ({ id }) => {
        const play = game?.installed?.play ?? null;

        return play !== null && Play.isAnyOf(["Idle", "Failed"])(model.play)
          ? start(`${play}&start=${encodeURIComponent(id)}`)
          : $;
      },
      ClickedYes: () => (Play.is("Consent")(model.play) ? install(true, afterYes()) : $),
      ClickedNo: () => (Play.is("Consent")(model.play) ? $.evolve({ play: Play.Idle() }) : $),
      ClickedCancel: () =>
        installing !== null && installing.build.job !== null && !installing.stopping
          ? $.evolve({ play: Play.Installing({ ...installing, stopping: true }) }).run(
              CancelJob.make({ job: installing.build.job }),
            )
          : $,
      ClickedDone: () => $.evolve({ play: Play.Idle() }).run(LookAgain.make()),
      ReceivedInstallEvent: ({ event }) => {
        if (installing === null) {
          return $;
        }

        const build = step(installing.build, event);
        const now = $.evolve({ play: Play.Installing({ ...installing, build }) });

        if (event.event !== "job") {
          return now;
        }

        if (event.state === "done") {
          return now.run(FindPlay.make({ name: props.name }));
        }

        if (event.state === "failed") {
          return $.evolve({ play: Play.Failed({ message: build.error ?? "The install stopped." }) });
        }

        if (event.state === "cancelled") {
          return $.evolve({
            play: Play.Idle(),
            notice: "Stopped. What was done is kept; nothing of it was installed.",
          });
        }

        return now;
      },
      FailedInstall: ({ message }) =>
        installing === null ? $ : $.evolve({ play: Play.Failed({ message: `PISCO did not answer: ${message}` }) }),
      // The stream ended: after its last event, or before it, when the connection broke.
      EndedInstall: () =>
        installing === null || ended(installing.build)
          ? $
          : $.evolve({ play: Play.Failed({ message: "The connection to PISCO ended before the install did." }) }),
      SucceededFindPlay: ({ play, window }) =>
        installing === null
          ? $
          : window
            ? open()
            : play === null
              ? $.evolve({ play: Play.Failed({ message: "PISCO gave no address to play it at." }) })
              : start(play),
      FailedFindPlay: ({ message }) => (installing === null ? $ : $.evolve({ play: Play.Failed({ message }) })),
      StartedPlayer: ({ firstMs }) =>
        Play.is("Starting")(model.play) ? $.evolve({ play: Play.Running({ ...model.play, firstMs }) }) : $,
      ExitedPlayer: ({ code, ms }) =>
        isPlaying(model.play)
          ? $.evolve({ play: Play.Ended({ play: model.play.play, run: model.play.run, code, ms }) })
          : $,
      CrashedPlayer: ({ code, line }) =>
        isPlaying(model.play)
          ? $.evolve({ play: Play.Failed({ message: `It stopped unexpectedly (exit ${code}): ${line}` }) })
          : $,
      RefusedPlayer: ({ what }) =>
        isPlaying(model.play) ? $.evolve({ play: Play.Failed({ message: refusals[what] }) }) : $,
      StoppedPlayer: () => (isPlaying(model.play) ? $.evolve({ play: Play.Idle() }) : $),
      // Its window closed: the page is as before. One that did not end well says its last line.
      ReceivedRunEvent: ({ event }) =>
        event.state === "running" || !Play.is("Window")(model.play)
          ? $
          : event.code === 0
            ? $.evolve({ play: Play.Idle() })
            : $.evolve({
                play: Play.Failed({
                  message: `It stopped unexpectedly (exit ${event.code ?? "unknown"}): ${event.line ?? "it said nothing."}`,
                }),
              }),
      FailedRun: ({ message }) => (Play.is("Window")(model.play) ? $.evolve({ play: Play.Failed({ message }) }) : $),
      EndedRun: () =>
        Play.is("Window")(model.play)
          ? $.evolve({
              play: Play.Failed({
                message: "The connection to PISCO ended. The game may still be open in its window.",
              }),
            })
          : $,
      PressedPad: ({ action }) => {
        if (action === "details" || action === "menu") {
          return $;
        }

        if (action !== "back") {
          return $.run(moveOrPress(action));
        }

        return Play.is("Consent")(model.play) ? $.evolve({ play: Play.Idle() }) : installing === null ? toLibrary() : $;
      },
    });
  },
  // The pad moves the focus, except while the game has the window: then it is the game's.
  // In the controller mode, Esc is B.
  subscriptions: ({ model, props }) =>
    hasPad(model.play)
      ? []
      : [
          padSubscription((action) => GamePageMessage.PressedPad({ action })),
          props.tv === true &&
            HtmlSubscription.keySequences([{ key: "Escape", message: GamePageMessage.PressedPad({ action: "back" }) }]),
        ],
  head: ({ queries, props }) => {
    const game = gameOf(queries.shelf, props.name);

    return [Head.title(`${game === null ? props.name : game.app.title} · PISCO Play`)];
  },
  view: (h, model) => {
    const tv = h.props.tv === true;

    const button = (message: GamePageMessage, label: string, primary = false) =>
      h.button
        .class(
          "rounded-full px-6 py-3 font-semibold transition-[scale,background-color] duration-200 ease-spring hover:scale-[1.03] active:scale-[0.97]",
          "focus-visible:outline-2 focus-visible:outline-offset-2 focus-visible:outline-white",
          primary
            ? "bg-power text-white shadow-[0_10px_30px_-10px] shadow-power hover:bg-power-2"
            : "text-ink-2 ring-1 ring-white/15 hover:bg-white/5 hover:text-ink",
        )
        .attr("type", "button")
        .on("click", message)
        .children(label);

    const library = h.a
      .class(
        "rounded-full px-6 py-3 font-semibold text-ink-2 no-underline ring-1 ring-white/15 hover:bg-white/5 hover:text-ink",
      )
      .attr("href", tv ? LauncherRoute.Tv.href() : LauncherRoute.Library.href())
      .children("Back to your games");

    const PlayButton = (app: CatalogueApp, label: string) =>
      h.button
        .class(
          "play-button",
          "inline-flex items-center gap-3 rounded-full bg-power font-semibold text-white shadow-[0_10px_30px_-10px] shadow-power",
          "transition-[scale,background-color] duration-200 ease-spring hover:scale-[1.03] hover:bg-power-2 active:scale-[0.97]",
          "focus-visible:outline-2 focus-visible:outline-offset-4 focus-visible:outline-white",
          tv ? "px-9 py-4.5 text-xl" : "px-8 py-4 text-lg",
        )
        .attrs({ type: "button", autofocus: "" })
        .on("click", GamePageMessage.ClickedPlay())
        .children(
          h.svg
            .class("size-4")
            .attrs({ viewBox: "0 0 16 16", fill: "currentColor", "aria-hidden": "true" })
            .children(h.path.attr("d", "M4 2.5v11l9.5-5.5z")),
          label === "Play" ? `Play ${app.title}` : label,
        );

    const box = "grid animate-fade gap-4 rounded-2xl bg-black/40 p-6 ring-1 ring-white/8 backdrop-blur-xl";

    const Consent = (game: Game) => {
      const { app } = game;
      // The game is the person's copy, and only what it needs beside it is downloaded.
      const needs = app.needs === "yours";

      return h.div
        .class(box)
        .attrs({ role: "group", "aria-label": needs ? "Download what it needs?" : "Download it from its maker?" })
        .children(
          h.h2
            .class("m-0 text-xl font-bold tracking-tight")
            .children(
              needs ? `Download what ${app.title} needs?` : `Download ${app.title} from ${app.publisher ?? app.maker}?`,
            ),
          h.p
            .class("m-0 text-sm leading-relaxed text-ink-2")
            .children(
              needs
                ? "PISCO downloads these from their makers’ own sites, checks each is the file it knows, and builds the game on this computer from them and your copy in Steam."
                : "PISCO downloads these from the maker’s own site, checks each is the file it knows, and builds the game on this computer.",
              app.build !== null && ` It took ${took(app.build.seconds * 1000)} on ${app.build.machine}.`,
            ),
          h.ul
            .class("m-0 grid list-none gap-2 p-0")
            .attr("role", "list")
            .children(
              fromMakers(game).map((input) =>
                h.li.key(input.id).children(
                  h.span.class("font-mono text-sm").children(input.file),
                  input.size !== null && h.span.class("text-sm text-ink-2").children(` (${mb(input.size)})`),
                  (input.url ?? []).map((url) =>
                    h.div.key(url).class("font-mono text-xs break-all text-muted").children(`from ${url}`),
                  ),
                ),
              ),
            ),
          h.div
            .class("flex gap-3")
            .children(
              button(GamePageMessage.ClickedYes(), "Yes, download and build it", true).attr("autofocus", ""),
              button(GamePageMessage.ClickedNo(), "No"),
            ),
        );
    };

    // How Steam gets a part it ships, as `pisco` says it. The console's address is text: PISCO Play's own window
    // opens web pages only.
    const FromSteam = (row: SteamApp) => {
      const line = row.depot_line ?? null;
      const byConsole = "console (steam://open/console) downloads it with this line:";
      // Steam has the game here without this part: to install it again would give the same.
      const without = line !== null && (row.other ?? null) !== null;

      return [
        h.p
          .class("mt-1 mb-0 text-sm text-ink-2")
          .children(
            without
              ? `Steam’s ${byConsole}`
              : line === null
                ? "Install it in Steam."
                : `Install it in Steam. Where Steam does not (a Windows game on a Mac, or on Linux without Steam Play), its ${byConsole}`,
          ),
        line !== null && h.div.class("mt-2").children(CommandLine(h, line, "steam")),
      ];
    };

    const NeedsFile = (game: Game) => {
      const { app } = game;
      const given = missing(game).map((input) => ({ input, row: game.steam.find((row) => row.input === input.id) }));

      return h.div
        .class(box)
        .attr("role", "group")
        .attr("aria-label", "It needs your file")
        .children(
          h.h2.class("m-0 text-xl font-bold tracking-tight").children(`${app.title} needs your copy`),
          h.ul
            .class("m-0 grid list-none gap-3 p-0")
            .attr("role", "list")
            .attr("aria-label", "Still to get")
            .children(
              given.map(({ input, row }) => {
                const get = app.get?.[input.id];

                return h.li
                  .key(input.id)
                  .children(
                    h.span.class("font-mono text-sm").children(input.file),
                    get !== undefined &&
                      h.p
                        .class("mt-1 mb-0 text-sm text-ink-2")
                        .children(
                          sentence(get.how),
                          get.page !== null && [
                            " ",
                            h.a.class("text-ink").attr("href", get.page).children(new URL(get.page).hostname),
                          ],
                        ),
                    row !== undefined && FromSteam(row),
                  );
              }),
            ),
          // (with a file of theirs still to give, Steam alone is not enough: the terminal's line below says the rest)
          given.every(({ row }) => row !== undefined) &&
            h.p
              .class("m-0 text-sm text-ink-2")
              .children(
                hasPart(game)
                  ? "Steam has the rest of it on this computer. Once this is there too, go back and press Play."
                  : "Once Steam has it, go back and press Play: PISCO finds it there by itself.",
              ),
          given.some(({ row }) => row === undefined) && [
            h.p
              .class("m-0 text-sm text-ink-2")
              .children(
                "Then, in a terminal, with the path of your file. It is read on this computer and sent nowhere.",
              ),
            app.install !== null && CommandLine(h, app.install),
          ],
          h.div.class("flex gap-3").children(button(GamePageMessage.ClickedDone(), "Back")),
        );
    };

    // A PISCO that builds nothing plays what another one built: an app's folder there is all it needs.
    const Elsewhere = ({ app }: Game) =>
      h.div
        .class(box)
        .attrs({ role: "group", "aria-label": "It is built on another computer" })
        .children(
          h.h2.class("m-0 text-xl font-bold tracking-tight").children(`${app.title} is built on another computer`),
          h.p
            .class("m-0 text-sm leading-relaxed text-ink-2")
            .children(
              "PISCO for Windows plays games and builds none. Install this one with PISCO in WSL, on Linux or on a Mac:",
            ),
          app.install !== null && CommandLine(h, app.install),
          h.p
            .class("m-0 text-sm leading-relaxed text-ink-2")
            .children(
              "Then give this computer the folder it is in there. From WSL, with your distribution’s name and yours:",
            ),
          CommandLine(h, `pisco install \\\\wsl.localhost\\<distribution>\\home\\<you>\\.pisco\\apps\\${app.name}`),
          h.div.class("flex gap-3").children(button(GamePageMessage.ClickedDone(), "Look again")),
        );

    const Chain = (game: Game) =>
      Play.match(model.play, {
        Idle: () =>
          game.elsewhere === true
            ? Elsewhere(game)
            : h.div.class("grid justify-items-start gap-3").children(
                PlayButton(game.app, "Play"),
                // (its native host has a way of its own)
                game.installed !== null &&
                  !game.installed.window &&
                  (game.installed.starts ?? []).map(({ id, title }) =>
                    button(GamePageMessage.ClickedStart({ id }), `Play with ${title}`).key(id),
                  ),
                h.p.class("m-0 text-sm text-ink-2").children(whatPlayDoes(game)),
                model.notice !== null && h.p.class("m-0 text-sm").attr("role", "status").children(model.notice),
              ),
        Consent: () => Consent(game),
        NeedsFile: () => NeedsFile(game),
        Installing: ({ build, stopping }) =>
          h.div
            .class(box)
            .children(
              BuildProgress(h, build, game.app.title),
              h.div
                .class("flex gap-3")
                .children(
                  stopping
                    ? h.span.class("text-sm text-ink-2").attr("role", "status").children("Stopping…")
                    : button(GamePageMessage.ClickedCancel(), "Cancel").attr(
                        "disabled",
                        build.job === null ? "" : undefined,
                      ),
                ),
            ),
        Starting: () => null,
        Running: () => null,
        Window: () =>
          h.p
            .class("m-0 text-ink-2")
            .attr("role", "status")
            .children(
              h.b.class("text-ink").children(`${game.app.title} is open in a window of its own.`),
              " Close it to come back here.",
            ),
        Ended: ({ code, ms }) =>
          h.div.class("grid justify-items-start gap-4").children(
            h.p
              .class("m-0 text-ink-2")
              .attr("role", "status")
              .children(
                h.b.class("text-ink").children(`${game.app.title} has ended`),
                `, exit ${code}, after ${took(ms)}.`,
              ),
            h.div.class("flex items-center gap-3").children(PlayButton(game.app, "Play again"), library),
          ),
        Failed: ({ message }) =>
          h.div
            .class("grid justify-items-start gap-4")
            .children(
              h.div
                .class("rounded-xl bg-[#ff6b6b]/10 px-4 py-3 text-sm text-[#ffb3b3] ring-1 ring-[#ff6b6b]/30")
                .attr("role", "alert")
                .children(message),
              h.div.class("flex items-center gap-3").children(PlayButton(game.app, "Try again"), library),
            ),
      });

    const Stage = (game: Game, play: string, run: number) =>
      h.section
        .class("launcher-stage")
        .attr("aria-label", game.app.title)
        .children(
          Player(h, {
            key: `run-${run}`,
            props: { app: game.app, play, start: true, place: "computer" },
            onEmit: {
              Started: ({ firstMs }) => GamePageMessage.StartedPlayer({ firstMs }),
              Exited: ({ code, ms }) => GamePageMessage.ExitedPlayer({ code, ms }),
              Crashed: ({ code, line }) => GamePageMessage.CrashedPlayer({ code, line }),
              Refused: ({ what }) => GamePageMessage.RefusedPlayer({ what }),
              Stopped: () => GamePageMessage.StoppedPlayer(),
            },
          }),
        );

    const Meta = (app: CatalogueApp) => {
      return h.div
        .class("flex flex-wrap items-center gap-x-4 gap-y-2 text-sm text-ink-2")
        .children(
          System(h, app),
          app.year !== null && h.span.class("font-mono").children(`${app.year}`),
          h.span.class("text-muted").children(app.maker),
          Level(h, app, "large"),
        );
    };

    const Devices = (app: CatalogueApp) =>
      (app.devices ?? []).length > 0 &&
      h.div
        .class("flex flex-wrap gap-2")
        .attr("aria-label", "It takes")
        .children(
          (app.devices ?? []).map((device) =>
            h.span
              .key(device)
              .class("rounded-full bg-white/6 px-3 py-1 text-sm text-ink-2 ring-1 ring-white/8")
              .children(device),
          ),
        );

    const Controls = (app: CatalogueApp) =>
      app.controls.length > 0 &&
      h.section
        .class("grid content-start gap-3")
        .children(
          h.h2.class("m-0 text-xs font-semibold tracking-[0.2em] text-muted uppercase").children("Controls"),
          h.dl
            .class("m-0 grid grid-cols-[minmax(7rem,auto)_1fr] gap-x-5 gap-y-2.5 text-sm")
            .children(
              app.controls.flatMap((control) => [
                h.dt.key(control.keys).class("font-medium text-ink").children(control.keys),
                h.dd.key(`${control.keys}: does`).class("m-0 text-ink-2").children(control.does),
              ]),
            ),
        );

    // For a mouse: the card's colours across the top, then what it is and the one button.
    const Page = (game: Game) => {
      const { app } = game;

      return h.div
        .class("pb-16")
        .children(
          h.div
            .class("relative -mx-10 h-72 overflow-hidden")
            .children(
              h.div
                .class("absolute inset-0 animate-fade-slow")
                .children(TitleCard(h, app, { wide: true, bare: true, class: "size-full rounded-none" })),
              h.div.class("absolute inset-0 bg-linear-to-t from-night via-night/40 to-transparent"),
            ),
          h.div
            .class("relative -mt-24 grid animate-rise gap-12 md:grid-cols-[minmax(0,1.4fr)_minmax(0,1fr)]")
            .children(
              h.div
                .class("grid content-start gap-5")
                .children(
                  h.div
                    .class("flex items-end gap-6")
                    .children(
                      h.div
                        .class("w-36 shrink-0 shadow-[0_30px_60px_-20px_rgb(0_0_0/0.9)]")
                        .children(TitleCard(h, app)),
                      h.div(
                        h.h1.class("m-0 text-5xl leading-none font-black tracking-tight").children(app.title),
                        app.subtitle !== null && h.p.class("mt-2 mb-0 text-lg text-ink-2").children(app.subtitle),
                      ),
                    ),
                  Meta(app),
                  h.p.class("m-0 max-w-2xl text-lg leading-relaxed text-ink-2").children(app.blurb),
                  Devices(app),
                  Chain(game),
                ),
              h.div.class("grid content-start gap-8 pt-28").children(Controls(app)),
            ),
        );
    };

    // For a controller: the card's colours fill the screen, the title large, the buttons named at the bottom.
    const TvPage = (game: Game) => {
      const { app } = game;

      return h.div
        .class("relative h-dvh overflow-hidden")
        .children(
          h.div
            .class(
              "absolute inset-y-0 right-0 w-[78%] animate-fade-slow [mask-image:linear-gradient(to_right,transparent,black_40%)]",
            )
            .children(TitleCard(h, app, { wide: true, bare: true, class: "size-full rounded-none" })),
          h.div.class("absolute inset-0 bg-linear-to-t from-night via-night/60 via-40% to-transparent"),
          h.div
            .class("relative grid h-full max-w-3xl animate-rise content-center gap-5 px-14 pb-20")
            .children(
              h.h1
                .class(
                  "m-0 text-[64px] leading-[0.95] font-black tracking-[-0.03em] text-balance [text-shadow:0_4px_30px_rgb(0_0_0/0.6)]",
                )
                .children(app.title),
              app.subtitle !== null && h.p.class("m-0 text-xl text-ink-2").children(app.subtitle),
              Meta(app),
              h.p.class("m-0 max-w-xl text-lg leading-relaxed text-ink-2").children(app.blurb),
              Devices(app),
              Chain(game),
            ),
          h.footer
            .class(
              "absolute inset-x-0 bottom-0 flex h-14 items-center gap-6 bg-black/45 px-8 text-sm font-semibold text-ink-2 backdrop-blur-xl",
            )
            .children(h.span.class("flex-1"), Hint(h, "B", "Back"), Hint(h, "A", "Choose")),
        );
    };

    const Missing = (body: View.Children<GamePageMessage, never>) =>
      h.div.class(tv ? "grid h-dvh content-center gap-4 px-14" : "grid gap-4 py-16").children(body);

    return h.div(
      AsyncResult.match(h.queries.shelf, {
        onInitial: () => Missing([h.p.class("text-muted").children("Asking PISCO…")]),
        onFailure: () =>
          Missing([
            h.div
              .attr("role", "alert")
              .children(h.h1.class("m-0 text-4xl font-black tracking-tight").children("PISCO did not answer")),
            library,
          ]),
        onSuccess: ({ value }) => {
          const game = value.find((g) => g.app.name === h.props.name) ?? null;

          if (game === null) {
            return Missing([
              h.h1.class("m-0 text-4xl font-black tracking-tight").children("Not a game PISCO knows"),
              h.p.class("m-0 text-ink-2").children(`The catalogue has no game called ${h.props.name}.`),
              h.div.children(library),
            ]);
          }

          const shown = tv ? TvPage(game) : Page(game);

          return Play.match(model.play, {
            Idle: () => shown,
            Consent: () => shown,
            NeedsFile: () => shown,
            Installing: () => shown,
            Starting: ({ play, run }) => Stage(game, play, run),
            Running: ({ play, run }) => Stage(game, play, run),
            Window: () => shown,
            Ended: () => shown,
            Failed: () => shown,
          });
        },
      }),
    );
  },
});

export const GamePage = GamePageNoDeps.pipe(
  Component.provide(
    Layer.mergeAll(
      ReadShelf.layer,
      InstallGame.layer,
      CancelJob.layer,
      LookAgain.layer,
      FindPlay.layer,
      OpenWindow.layer,
    ),
  ),
);
