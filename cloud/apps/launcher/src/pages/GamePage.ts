// SPDX-License-Identifier: GPL-2.0-or-later
// A game: its title card, what it is, how far it is checked, its controls, and one Play button that does whatever the
// game needs first (the chain, ../play/chain.ts), then gives it the window.
import { Array as Arr, Effect, Layer, Option, Schema, Stream } from "effect";
import { AsyncResult } from "effect/reactivity";
import { Command, Component, Head, Router, UiSchema } from "effect/ui";
import { Html } from "effect/ui/html";
import { BuildProgress } from "@pisco-cloud/local/BuildProgress";
import type { BuildSteps } from "@pisco-cloud/local/BuildSteps";
import { ended, step } from "@pisco-cloud/local/BuildSteps";
import { InstallEvent } from "@pisco-cloud/local/events";
import { Local } from "@pisco-cloud/local/Local";
import type { CatalogueApp } from "@pisco-cloud/store/catalogue/app";
import { mb, sentence, systemOf, took } from "@pisco-cloud/store/catalogue/words";
import { CommandLine } from "@pisco-cloud/store/components/CopyButton";
import { LevelMeter } from "@pisco-cloud/store/components/marks";
import { Poster } from "@pisco-cloud/store/components/Poster";
import { Player } from "@pisco-cloud/store/player/Player";
import { moveOrPress, padSubscription } from "../pad/Pads.ts";
import { PadAction } from "../pad/pad.ts";
import { afterYes, FirstStep, firstStep, isPlaying, Play } from "../play/chain.ts";
import { LauncherRoute } from "../routes.ts";
import { ReadShelf } from "../shelf/ReadShelf.ts";
import type { Game } from "../shelf/shelf.ts";

export const GamePageMessage = UiSchema.TaggedEnum({
  LoadedShelf: {},
  ClickedPlay: {},
  ClickedYes: {},
  ClickedNo: {},
  ClickedCancel: {},
  ClickedDone: {},
  ReceivedInstallEvent: { event: InstallEvent },
  FailedInstall: { message: Schema.String },
  EndedInstall: {},
  SucceededFindPlay: { play: Schema.String },
  FailedFindPlay: { message: Schema.String },
  StartedPlayer: { firstMs: Schema.Number },
  ExitedPlayer: { code: Schema.Number, ms: Schema.Number },
  CrashedPlayer: { code: Schema.Number, line: Schema.String },
  RefusedPlayer: { what: Schema.Literals(["isolation", "webgpu", "jspi", "absent"]) },
  StoppedPlayer: {},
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
                Option.flatMapNullishOr(
                  Arr.findFirst(apps, (app) => app.name === name),
                  (app) => app.play,
                ),
                {
                  onNone: () =>
                    GamePageMessage.FailedFindPlay({ message: `PISCO does not list ${name} as installed.` }),
                  onSome: (play) => GamePageMessage.SucceededFindPlay({ play }),
                },
              ),
            ),
            Effect.catch((error) => Effect.succeed(GamePageMessage.FailedFindPlay({ message: error.message }))),
          ),
    ),
  );
}

const refusals = {
  webgpu: "This window cannot draw it: it has no WebGPU.",
  isolation: "This window cannot share memory between threads: it was not served by PISCO.",
  jspi: "This window’s browser is too old for it.",
  absent: "The player did not answer.",
} as const;

// What Play will do, in a line under it.
const whatPlayDoes = (game: Game) => {
  if (game.installed !== null) {
    return "Installed. It starts at once.";
  }

  const sizes = {
    pull:
      game.app.download === null
        ? "Built by us: a click fetches it."
        : `Built by us: a click fetches ${mb(game.app.download.bytes)}.`,
    publisher: `Free from ${game.app.publisher ?? game.app.maker}: PISCO asks you, downloads it and builds it here, once.`,
    yours: game.inSteam
      ? "Its files are in your Steam library: PISCO builds it from them, once."
      : "Built from a copy you have.",
    checkout: "Built only from PISCO’s source for now.",
  };

  return sizes[game.app.needs];
};

const gameOf = (shelf: AsyncResult.AsyncResult<ReadonlyArray<Game>, unknown>, name: string): Game | null =>
  AsyncResult.isSuccess(shelf) ? (shelf.value.find((game) => game.app.name === name) ?? null) : null;

export const GamePageNoDeps = Html.component({
  name: "GamePage",
  props: Schema.Struct({ name: Schema.String, then: Schema.optional(Schema.Literal("play")) }),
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
        Ask: () => $.evolve({ play: Play.Consent(), notice: null }),
        Install: ({ build, fetch }) => install(fetch, build),
        Tell: ({ play }) => $.evolve({ play, notice: null }),
      });
    };

    const toLibrary = () => $.run(Router.push(LauncherRoute, LauncherRoute.Library({})).pipe(Command.asNoop));

    const installing = Play.is("Installing")(model.play) ? model.play : null;

    return GamePageMessage.match(message, {
      // `then=play`: the click was made elsewhere (a pisco:// link, the store), once the game is known.
      LoadedShelf: () => {
        if (props.then !== "play" || model.asked || game === null || !Play.is("Idle")(model.play)) {
          return $;
        }

        return begin()
          .evolve({ asked: true })
          .run(
            Router.replace(LauncherRoute, LauncherRoute.Game({ params: { name: props.name } })).pipe(Command.asNoop),
          );
      },
      ClickedPlay: () =>
        Play.is("Ended")(model.play)
          ? start(model.play.play)
          : Play.isAnyOf(["Idle", "Failed"])(model.play)
            ? begin()
            : $,
      ClickedYes: () => (Play.is("Consent")(model.play) ? install(true, afterYes()) : $),
      ClickedNo: () => (Play.is("Consent")(model.play) ? $.evolve({ play: Play.Idle() }) : $),
      ClickedCancel: () =>
        installing !== null && installing.build.job !== null && !installing.stopping
          ? $.evolve({ play: Play.Installing({ ...installing, stopping: true }) }).run(
              CancelJob.make({ job: installing.build.job }),
            )
          : $,
      ClickedDone: () => $.evolve({ play: Play.Idle() }),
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
      SucceededFindPlay: ({ play }) => (installing === null ? $ : start(play)),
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
      PressedPad: ({ action }) => {
        if (action !== "back") {
          return $.run(moveOrPress(action));
        }

        return Play.is("Consent")(model.play) ? $.evolve({ play: Play.Idle() }) : installing === null ? toLibrary() : $;
      },
    });
  },
  // The pad moves the focus, except while the game has the window: then it is the game's.
  subscriptions: ({ model }) =>
    isPlaying(model.play) ? [] : [padSubscription((action) => GamePageMessage.PressedPad({ action }))],
  head: ({ queries, props }) => {
    const game = gameOf(queries.shelf, props.name);

    return [Head.title(`${game === null ? props.name : game.app.title} · PISCO Play`)];
  },
  view: (h, model) => {
    const button = (message: GamePageMessage, label: string, ...classes: ReadonlyArray<string>) =>
      h.button
        .class("button", ...classes)
        .attr("type", "button")
        .on("click", message)
        .children(label);

    const library = h.a.class("button").attr("href", LauncherRoute.Library.href()).children("Back to your games");

    const PlayButton = (app: CatalogueApp, label: string) =>
      h.button
        .class("button", "button--power", "button--lg", "play-button")
        .attrs({ type: "button", autofocus: "" })
        .on("click", GamePageMessage.ClickedPlay())
        .children(label === "Play" ? `Play ${app.title}` : label);

    const Consent = (app: CatalogueApp) => {
      const fetched = app.inputs.filter(({ how }) => how === "publisher");

      return h.div
        .class("consent")
        .attrs({ role: "group", "aria-label": "Download it from its maker?" })
        .children(
          h.h2.class("t-heading").children(`Download ${app.title} from ${app.publisher ?? app.maker}?`),
          h.p
            .class("t-small")
            .children(
              "PISCO downloads these from the maker’s own site, checks each is the file it knows, and builds the game on this computer.",
              app.build !== null && ` It took ${took(app.build.seconds * 1000)} on ${app.build.machine}.`,
            ),
          h.ul.attr("role", "list").children(
            fetched.map((input) =>
              h.li.key(input.id).children(
                h.span.class("mono", "t-small").children(input.file),
                input.size !== null && h.span.class("t-small").children(` (${mb(input.size)})`),
                (input.url ?? []).map((url) =>
                  h.div.key(url).class("mono", "t-small", "muted").children(`from ${url}`),
                ),
              ),
            ),
          ),
          h.div
            .class("row")
            .children(
              button(GamePageMessage.ClickedYes(), "Yes, download and build it", "button--power").attr("autofocus", ""),
              button(GamePageMessage.ClickedNo(), "No"),
            ),
        );
    };

    const NeedsFile = (app: CatalogueApp) => {
      const given = app.inputs.filter(({ how }) => how === "yours");

      return h.div
        .class("consent")
        .attr("role", "group")
        .attr("aria-label", "It needs your file")
        .children(
          h.h2.class("t-heading").children(`${app.title} needs your copy`),
          h.ul.attr("role", "list").children(
            given.map((input) => {
              const get = app.get?.[input.id];

              return h.li
                .key(input.id)
                .children(
                  h.span.class("mono", "t-small").children(input.file),
                  get !== undefined &&
                    h.p
                      .class("t-small")
                      .children(
                        sentence(get.how),
                        get.page !== null && [" ", h.a.attr("href", get.page).children(new URL(get.page).hostname)],
                      ),
                );
            }),
          ),
          h.p
            .class("t-small")
            .children("Then, in a terminal, with the path of your file. It is read on this computer and sent nowhere."),
          app.install !== null && CommandLine(h, app.install),
          h.div.class("row").children(button(GamePageMessage.ClickedDone(), "Back")),
        );
    };

    const Chain = (game: Game) =>
      Play.match(model.play, {
        Idle: () =>
          h.div
            .class("chain")
            .children(
              PlayButton(game.app, "Play"),
              h.p.class("t-small", "muted").children(whatPlayDoes(game)),
              model.notice !== null && h.p.attr("role", "status").children(model.notice),
            ),
        Consent: () => Consent(game.app),
        NeedsFile: () => NeedsFile(game.app),
        Installing: ({ build, stopping }) =>
          h.div
            .class("chain")
            .children(
              BuildProgress(h, build, game.app.title),
              h.div
                .class("row")
                .children(
                  stopping
                    ? h.span.attr("role", "status").children("Stopping…")
                    : button(GamePageMessage.ClickedCancel(), "Cancel").attr(
                        "disabled",
                        build.job === null ? "" : undefined,
                      ),
                ),
            ),
        Starting: () => null,
        Running: () => null,
        Ended: ({ code, ms }) =>
          h.div
            .class("chain")
            .children(
              h.p
                .attr("role", "status")
                .children(h.b(`${game.app.title} has ended`), `, exit ${code}, after ${took(ms)}.`),
              h.div.class("row").children(PlayButton(game.app, "Play again"), library),
            ),
        Failed: ({ message }) =>
          h.div
            .class("chain")
            .children(
              h.div.class("build__error").attr("role", "alert").children(message),
              h.div.class("row").children(PlayButton(game.app, "Try again"), library),
            ),
      });

    const Stage = (game: Game, play: string, run: number) =>
      h.section
        .class("stage", "launcher-stage")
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

    const Page = (game: Game) => {
      const { app } = game;
      const system = systemOf(app);

      return h.div.class("game").children(
        h.div
          .class("stack")
          .children(
            Poster(h, app),
            app.controls.length > 0 &&
              h.section.children(
                h.h2.class("t-label").children("Controls"),
                h.dl
                  .class("facts")
                  .children(
                    app.controls.flatMap((control) => [
                      h.dt.key(control.keys).children(control.keys),
                      h.dd.key(`${control.keys}: does`).children(control.does),
                    ]),
                  ),
              ),
          ),
        h.div.class("stack").children(
          h.h1(app.title, app.subtitle !== null && h.small(app.subtitle)),
          h.div
            .class("row")
            .children(
              h.span.class("system").attr("data-system", system.id).children(system.label),
              app.year !== null && h.span.class("t-small", "num").children(`${app.year}`),
              h.span.class("t-small", "muted").children(app.maker),
              LevelMeter(h, app, "large"),
            ),
          h.p.class("t-lede").children(app.blurb),
          (app.devices ?? []).length > 0 &&
            h.div
              .class("devices")
              .attr("aria-label", "It takes")
              .children((app.devices ?? []).map((device) => h.span.key(device).class("chip").children(device))),
          Chain(game),
        ),
      );
    };

    return h.div(
      AsyncResult.match(h.queries.shelf, {
        onInitial: () => h.p.class("empty").children("Asking PISCO…"),
        onFailure: () =>
          h.div.attr("role", "alert").children(h.h1.class("t-title").children("PISCO did not answer"), library),
        onSuccess: ({ value }) => {
          const game = value.find((g) => g.app.name === h.props.name) ?? null;

          if (game === null) {
            return h.div
              .class("shelf-head", "stack")
              .children(
                h.h1.class("t-title").children("Not a game PISCO knows"),
                h.p(`The catalogue has no game called ${h.props.name}.`),
                library,
              );
          }

          return Play.match(model.play, {
            Idle: () => Page(game),
            Consent: () => Page(game),
            NeedsFile: () => Page(game),
            Installing: () => Page(game),
            Starting: ({ play, run }) => Stage(game, play, run),
            Running: ({ play, run }) => Stage(game, play, run),
            Ended: () => Page(game),
            Failed: () => Page(game),
          });
        },
      }),
    );
  },
});

export const GamePage = GamePageNoDeps.pipe(
  Component.provide(Layer.mergeAll(ReadShelf.layer, InstallGame.layer, CancelJob.layer, FindPlay.layer)),
);
