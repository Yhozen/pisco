// SPDX-License-Identifier: GPL-2.0-or-later
// The Player: an app's poster, and after a click the app itself, in the frame of PISCO's own player (docs/player.md).
// Its states are those of docs/design/store/player.html. Nothing of an app is fetched before the click: the frame is
// not there until then.
import { Effect, Schema } from "effect";
import type { View } from "effect/ui";
import { Command, Mount, UiSchema } from "effect/ui";
import { Html, HtmlCommand } from "effect/ui/html";
import type { CatalogueApp as App } from "../catalogue/app.ts";
import { CatalogueApp } from "../catalogue/app.ts";
import { mb, took, verbOf } from "../catalogue/words.ts";
import { Copied, CopyButton } from "../components/CopyButton.ts";
import { FullScreenIcon, KeyboardIcon, PlayIcon, RestartIcon, StopIcon } from "../components/icons.ts";
import { SystemDot } from "../components/marks.ts";
import { Poster } from "../components/Poster.ts";
import { StoreRoute } from "../routes.ts";
import { EnterFullScreen, FollowFullScreen, FollowPlayer, Frame, Screen, TellPlayer } from "./browser.ts";
import { PlayerSays } from "./messages.ts";
import { hear, Phase } from "./phase.ts";

const Stage = UiSchema.TaggedEnum({
  Poster: {},
  Recording: {},
  // `src` is kept from the click: were it made in the view, new arguments would load the frame again under the person.
  Framed: { run: Schema.Number, src: Schema.String, phase: Phase },
});

export const PlayerMessage = UiSchema.TaggedEnum({
  ClickedStart: {},
  ClickedStop: {},
  ClickedCancel: {},
  ClickedRestart: {},
  ClickedRecording: {},
  ClickedBack: {},
  ClickedFullScreen: {},
  LoadedFrame: { run: Schema.Number },
  ElapsedSilence: { run: Schema.Number },
  Heard: { run: Schema.Number, says: PlayerSays },
  EndedEnterFullScreen: { entered: Schema.Boolean },
  ChangedFullScreen: { full: Schema.Boolean },
  ElapsedNotice: { id: Schema.Number },
});

export type PlayerMessage = typeof PlayerMessage.Type;

// What a run came to, for a page that follows it (the launcher's chain): the app's first picture or line, its end, a
// crash, a browser that cannot run it, and the frame given up for the poster.
export const PlayerEvents = UiSchema.TaggedEnum({
  Started: { firstMs: Schema.Number },
  Exited: { code: Schema.Number, ms: Schema.Number },
  Crashed: { code: Schema.Number, line: Schema.String },
  Refused: { what: Schema.Literals(["isolation", "webgpu", "jspi", "absent"]) },
  Stopped: {},
});

export type PlayerEvents = typeof PlayerEvents.Type;

const StartButton = Html.ref("StartButton", "button");

const FullScreenButton = Html.ref("FullScreenButton", "button");

// A page that is not the player (a 404, say) loads and says nothing.
export const WaitForWord = Command.make("WaitForWord", { args: { run: Schema.Number } }, ({ run }) =>
  Effect.as(Effect.sleep("5 seconds"), PlayerMessage.ElapsedSilence({ run })),
);

export const WaitNotice = Command.make("WaitNotice", { args: { id: Schema.Number } }, ({ id }) =>
  Effect.as(Effect.sleep("2600 millis"), PlayerMessage.ElapsedNotice({ id })),
);

const sourceOf = (play: string, args: string | undefined): string =>
  `${play}&embed=1&autostart=1${args === undefined || args === "" ? "" : `&args=${encodeURIComponent(args)}`}`;

const missing = {
  webgpu: {
    label: "This browser cannot draw it",
    title: (app: App) => `${app.title} needs WebGPU, which this browser does not have.`,
    what: "Chrome and Edge 113 or later have it on Windows, macOS and ChromeOS; Safari since macOS 26. On Linux, Chrome needs it turned on (chrome://flags, “Unsafe WebGPU”).",
    bar: "No WebGPU",
  },
  isolation: {
    label: "Cannot run here",
    title: (app: App) => `${app.title} cannot run in this page.`,
    what: "This page was not served with the headers a program needs to share memory between its threads. It works on the store’s own site.",
    bar: "No shared memory",
  },
  jspi: {
    label: "Cannot run here",
    title: (app: App) => `${app.title} needs a newer browser.`,
    what: "It needs a part of WebAssembly (JavaScript promise integration) that this browser does not have. A recent Chrome or Edge has it.",
    bar: "No promise integration",
  },
  absent: {
    label: "Cannot run here",
    title: (app: App) => `${app.title} cannot run in this page.`,
    what: "This copy of the site has no player beside it, or it did not answer.",
    bar: "No player",
  },
} as const;

const stepWords = {
  fetching: (app: App) => `Getting ${app.title}`,
  compiling: () => "Preparing its code for this computer",
  starting: (app: App) => (app.type === "game" ? "Starting the game" : "Starting the program"),
} as const;

const stepOrder = ["fetching", "compiling", "starting"] as const;

export const PlayerNoDeps = Html.component({
  name: "Player",
  // `args`: what to run the app with, in place of its own arguments. `start`: the click was made already (the
  // launcher's Play), so it starts at once. `place`: "computer" when PISCO serves the page, which has no store's pages
  // to link to.
  props: Schema.Struct({
    app: CatalogueApp,
    play: Schema.String,
    args: Schema.optional(Schema.String),
    start: Schema.optional(Schema.Boolean),
    place: Schema.optional(Schema.Literals(["web", "computer"])),
  }),
  model: Schema.Struct({
    stage: Stage,
    runs: Schema.Number,
    fullScreen: Schema.Boolean,
    notice: Schema.NullOr(Schema.Struct({ id: Schema.Number, text: Schema.String })),
    notices: Schema.Number,
  }),
  message: PlayerMessage,
  events: PlayerEvents,
}).make({
  init: ($) => ({
    stage:
      $.props.start === true
        ? Stage.Framed({ run: 1, src: sourceOf($.props.play, $.props.args), phase: Phase.Opening() })
        : Stage.Poster(),
    runs: $.props.start === true ? 1 : 0,
    fullScreen: false,
    notice: null,
    notices: 0,
  }),
  update: ($, message) => {
    const { model, props } = $;

    const start = () => {
      const run = model.runs + 1;

      return $.evolve({
        runs: run,
        stage: Stage.Framed({ run, src: sourceOf(props.play, props.args), phase: Phase.Opening() }),
      });
    };

    // The button that was clicked goes with the bar: the focus goes to the start button, not to the top of the page.
    const toPoster = () =>
      $.evolve({ stage: Stage.Poster() })
        .run(HtmlCommand.Focus.make({ ref: StartButton }).pipe(Command.asNoop))
        .emit(PlayerEvents.Stopped());

    const notify = (text: string, stage = model.stage) => {
      const id = model.notices + 1;

      return $.evolve({ stage, notice: { id, text }, notices: id }).run(WaitNotice.make({ id }));
    };

    // A message of a frame that is gone changes nothing.
    const framed = (run: number) => (Stage.is("Framed")(model.stage) && model.stage.run === run ? model.stage : null);

    const leave = (to: "poster" | "again") =>
      Stage.is("Framed")(model.stage) && Phase.is("Running")(model.stage.phase)
        ? $.evolve({ stage: Stage.Framed({ ...model.stage, phase: Phase.Leaving({ to }) }) }).run(
            TellPlayer.make({
              message: to === "poster" ? { type: "stop" } : { type: "restart", args: props.args },
            }).pipe(Command.asNoop),
          )
        : $;

    return PlayerMessage.match(message, {
      ClickedStart: start,
      ClickedStop: () => leave("poster"),
      ClickedRestart: () => leave("again"),
      // Before its first picture an app has saved nothing: its frame can go at once.
      ClickedCancel: toPoster,
      ClickedRecording: () => $.evolve({ stage: Stage.Recording() }),
      ClickedBack: toPoster,
      ClickedFullScreen: () => $.run(EnterFullScreen.make({}).pipe(Command.map(PlayerMessage.EndedEnterFullScreen))),
      LoadedFrame: ({ run }) => {
        const stage = framed(run);

        return stage !== null && Phase.is("Opening")(stage.phase) ? $.run(WaitForWord.make({ run })) : $;
      },
      ElapsedSilence: ({ run }) => {
        const stage = framed(run);

        return stage !== null && Phase.is("Opening")(stage.phase)
          ? $.evolve({ stage: Stage.Framed({ ...stage, phase: Phase.Unsupported({ what: "absent" }) }) }).emit(
              PlayerEvents.Refused({ what: "absent" }),
            )
          : $;
      },
      Heard: ({ run, says }) => {
        const stage = framed(run);

        if (stage === null) {
          return $;
        }

        // Its page is there again, what it saved is written: the frame can go.
        if (says.type === "ready" && Phase.is("Leaving")(stage.phase) && stage.phase.to === "poster") {
          return toPoster();
        }

        const phase = hear(stage.phase, says);
        const heard = Stage.Framed({ ...stage, phase });

        if (says.type === "first-frame" && Phase.is("Running")(phase)) {
          return $.evolve({ stage: heard })
            .run(HtmlCommand.Focus.make({ ref: Frame }).pipe(Command.asNoop))
            .emit(PlayerEvents.Started({ firstMs: phase.firstMs }));
        }

        const ended = Phase.match(phase, {
          Opening: () => null,
          Loading: () => null,
          Running: () => null,
          Leaving: () => null,
          Ended: ({ code, ms }) => PlayerEvents.Exited({ code, ms }),
          Crashed: ({ code, line }) => PlayerEvents.Crashed({ code, line }),
          Unsupported: ({ what }) => PlayerEvents.Refused({ what }),
        });

        if (ended !== null && !Phase.isAnyOf(["Ended", "Crashed", "Unsupported"])(stage.phase)) {
          return $.evolve({ stage: heard }).emit(ended);
        }

        if (says.type === "save") {
          return notify(`Saved. ${props.app.title}’s save is kept in this browser.`, heard);
        }

        if (says.type === "keyboard" && says.why === "esc") {
          return notify("The keyboard is yours again.", heard).run(
            HtmlCommand.Focus.make({ ref: FullScreenButton }).pipe(Command.asNoop),
          );
        }

        return $.evolve({ stage: heard });
      },
      EndedEnterFullScreen: ({ entered }) =>
        entered
          ? $.run(HtmlCommand.Focus.make({ ref: Frame }).pipe(Command.asNoop))
          : notify("This browser did not give it the full screen."),
      ChangedFullScreen: ({ full }) => $.evolve({ fullScreen: full }),
      ElapsedNotice: ({ id }) => (model.notice?.id === id ? $.evolve({ notice: null }) : $),
    });
  },
  view: (h, { fullScreen, notice, stage }) => {
    const { app } = h.props;
    const verb = verbOf(app);
    const recording = app.media?.recording?.endsWith(".mp4") === true ? app.media.recording : null;
    const phase = Stage.is("Framed")(stage) ? stage.phase : null;
    const shown = phase !== null && Phase.isAnyOf(["Running", "Leaving", "Ended", "Crashed"])(phase);

    const button = (message: PlayerMessage, ...classes: ReadonlyArray<string>) =>
      h.button
        .class("button", ...classes)
        .attr("type", "button")
        .on("click", message);

    const layer = (name: string, scrim: string | null, ...children: View.Children<PlayerMessage, never>) =>
      h.div
        .key(name)
        .class("player-layer")
        .children(h.div.class("scrim", scrim !== null && `scrim--${scrim}`), ...children);

    const status = (light: "off" | "on" | "ok" | "bad", words: string) =>
      h.span
        .class("stage__status")
        .attr("role", "status")
        .children(
          h.span
            .class("light")
            .attr("data-on", light === "on" ? "" : undefined)
            .attr("data-ok", light === "ok" ? "" : undefined)
            .attr("data-bad", light === "bad" ? "" : undefined),
          words,
        );

    const grow = h.span.class("grow");
    const first = app.needs_gpu ? "first picture" : "first line";

    const ready = () =>
      layer(
        "ready",
        null,
        h.div.class("start").children(
          h.button
            .ref(StartButton)
            .class("start__button")
            .attrs({ type: "button", "aria-label": `${verb} ${app.title}` })
            .on("click", PlayerMessage.ClickedStart())
            .children(PlayIcon(h)),
          h.span.class("start__label").attr("aria-hidden", "true").children(`${verb} ${app.title}`),
          app.download !== null && h.span.class("start__note").children(mb(app.download.bytes)),
        ),
      );

    const loading = (now: (typeof stepOrder)[number], bytes: number) =>
      layer(
        "loading",
        "dark",
        h.div.class("player-state").children(
          h.span.class("t-label").children(`Starting ${app.title}`),
          h.ol
            .class("steps")
            .attr("role", "list")
            .children(
              stepOrder.map((step, at) => {
                const place = at - stepOrder.indexOf(now);

                return h.li
                  .key(step)
                  .attr("data-state", place < 0 ? "done" : place === 0 ? "now" : "next")
                  .attr("aria-current", place === 0 ? "step" : undefined)
                  .children(
                    h.span(stepWords[step](app)),
                    h.span.class("num").children(place === 0 && bytes > 0 ? mb(bytes) : ""),
                  );
              }),
            ),
          h.div
            .class("progress")
            .attrs({ "data-indeterminate": "", role: "progressbar", "aria-label": `Starting ${app.title}` })
            .children(h.div.class("progress__track").children(h.div.class("progress__indicator"))),
        ),
      );

    const overlay = () => {
      if (phase === null) {
        return Stage.is("Poster")(stage) ? ready() : null;
      }

      return Phase.match(phase, {
        Opening: () => loading("fetching", 0),
        Loading: ({ bytes, step }) => loading(step, bytes),
        Running: () => null,
        Leaving: () => null,
        // A program's output stays to be read; a game's last picture goes dim under the way back in.
        Ended: ({ ms }) =>
          app.needs_gpu
            ? layer(
                "ended",
                "half",
                h.div
                  .class("player-state", "player-state--middle")
                  .children(
                    h.h3(`${app.title} ${app.type === "game" ? "has ended" : "finished"}.`),
                    h.p(`It ran for ${took(ms)}. ${app.saves ?? ""}`),
                    h.div
                      .class("row")
                      .children(button(PlayerMessage.ClickedStart(), "button--power").children(`${verb} again`)),
                  ),
              )
            : null,
        Crashed: ({ line, ms, report }) =>
          layer(
            "crashed",
            "dark",
            h.div
              .class("player-state")
              .attr("role", "alert")
              .children(
                h.span.class("t-label", "t-label--bad").children("Stopped unexpectedly"),
                h.h3(`${app.title} stopped after ${took(ms)}.`),
                h.p(
                  "It is a fault of PISCO’s, not of your computer. Starting again may get past it; if it does not, the report says where it stopped.",
                ),
                h.pre.class("player-state__line", "mono").children(line),
                h.div.class("row").children(
                  button(PlayerMessage.ClickedStart(), "button--power").children("Start again"),
                  CopyButton(h, {
                    key: "report",
                    props: { label: "Copy the report", what: Copied.Text({ text: report }) },
                  }),
                ),
              ),
          ),
        Unsupported: ({ what }) =>
          layer(
            "unsupported",
            "dark",
            h.div
              .class("player-state")
              .attr("role", "alert")
              .children(
                h.span.class("t-label").children(missing[what].label),
                h.h3(missing[what].title(app)),
                h.p(missing[what].what),
                h.div.class("row").children(
                  recording !== null &&
                    button(PlayerMessage.ClickedRecording(), "button--power").children("Watch a recording"),
                  h.props.place !== "computer" &&
                    h.a
                      .class("button")
                      .attr("href", StoreRoute.Get.href({ search: { app: h.props.app.name } }))
                      .children("Run it on your computer"),
                ),
              ),
          ),
      });
    };

    const startAgain = (message: PlayerMessage) =>
      button(message).attr("aria-label", "Start again").children(RestartIcon(h));

    const cancel = () => [
      status("on", "Starting"),
      grow,
      button(PlayerMessage.ClickedCancel(), "button--words").children("Cancel"),
    ];

    const bar = () => {
      if (phase === null) {
        return Stage.is("Recording")(stage)
          ? [
              status("off", `A recording, not ${app.title} itself`),
              grow,
              button(PlayerMessage.ClickedBack(), "button--words").children("Back"),
            ]
          : [
              status("off", app.title),
              SystemDot(h, app),
              grow,
              app.download !== null && h.span.class("num").children(mb(app.download.bytes)),
            ];
      }

      return Phase.match(phase, {
        Opening: cancel,
        Loading: cancel,
        Leaving: ({ to }) => [status("on", to === "poster" ? "Stopping" : "Starting again")],
        Running: ({ firstMs, keyboard }) => [
          status("on", "Running"),
          h.span.class("num").children(`${first} at ${took(firstMs)}`),
          grow,
          app.needs_gpu &&
            h.span
              .class("keys-pill")
              .children(
                KeyboardIcon(h),
                h.span
                  .attr("data-keys-text", "")
                  .children(
                    keyboard === "app"
                      ? [
                          h.span.class("long").children("It has the keyboard. Hold ", h.kbd("Esc"), " to take it back"),
                          h.span.class("short").children("Hold ", h.kbd("Esc"), ": keyboard back"),
                        ]
                      : "Click it to give it the keyboard",
                  ),
              ),
          startAgain(PlayerMessage.ClickedRestart()),
          button(PlayerMessage.ClickedFullScreen())
            .ref(FullScreenButton)
            .attr("aria-label", "Full screen")
            .children(FullScreenIcon(h), h.span("Full screen")),
          button(PlayerMessage.ClickedStop()).attr("aria-label", "Stop").children(StopIcon(h), h.span("Stop")),
        ],
        Ended: ({ code, firstMs, ms }) => [
          status("ok", app.type === "game" ? "Ended" : `Finished, exit ${code}`),
          firstMs !== null &&
            !app.needs_gpu &&
            h.span.class("num").children(`${first} at ${took(firstMs)}, done at ${took(ms)}`),
          grow,
          startAgain(PlayerMessage.ClickedStart()),
          h.props.place !== "computer" &&
            CopyButton(h, {
              key: "share",
              props: {
                label: "Share",
                what: Copied.Address({ path: StoreRoute.App.href({ params: { name: app.name } }) }),
              },
            }),
        ],
        Crashed: ({ code }) => [status("bad", `Stopped, exit ${code}`)],
        Unsupported: ({ what }) => [status("bad", "Not running"), grow, h.span(missing[what].bar)],
      });
    };

    return h.div.class("player").children(
      h.div
        .ref(Screen)
        .class("stage__screen")
        .attr("data-shown", shown || Stage.is("Recording")(stage) ? "" : undefined)
        .onMount(FollowFullScreen().pipe(Mount.map((full) => PlayerMessage.ChangedFullScreen({ full }))))
        .children(
          Poster(h, app),
          Stage.is("Framed")(stage) &&
            h.iframe
              .key(`run-${stage.run}`)
              .ref(Frame)
              .class("stage__frame", Phase.is("Ended")(stage.phase) && app.needs_gpu && "is-dim")
              .attrs({
                src: stage.src,
                title: `${app.title}, running`,
                allow: "autoplay; fullscreen; gamepad",
              })
              .attr("data-waiting", shown ? undefined : "")
              .attr("inert", shown ? undefined : "")
              .on("load", PlayerMessage.LoadedFrame({ run: stage.run }))
              .onMount(FollowPlayer().pipe(Mount.map((says) => PlayerMessage.Heard({ run: stage.run, says })))),
          Stage.is("Recording")(stage) &&
            recording !== null &&
            h.video
              .key("recording")
              .class("stage__frame")
              .attrs({
                src: recording,
                autoplay: "",
                loop: "",
                playsinline: "",
                controls: "",
                "aria-label": `A recording of ${app.title} running in PISCO`,
              }),
          overlay(),
          fullScreen &&
            h.div.key("hint").class("fs-hint").children("Full screen. Hold ", h.kbd("Esc"), " to leave it."),
          h.div
            .key("notices")
            .class("player-notices")
            .attr("role", "status")
            .children(notice !== null && h.div.key(`${notice.id}`).class("toast").children(notice.text)),
        ),
      h.div.class("stage__bar").children(...bar()),
    );
  },
});

export const Player = PlayerNoDeps;
