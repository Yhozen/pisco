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
import { button as styled, num } from "../ui/style.ts";
import { EnterFullScreen, FollowFullScreen, FollowPlayer, Frame, Screen, TellPlayer } from "./browser.ts";
import { PlayerSays } from "./messages.ts";
import { hear, Phase } from "./phase.ts";
import { Light, stageBar, stageScreen, stageStatus } from "./stage.ts";

// ---- Its classes (Tailwind; the stage's own are in stage.ts) ----
// The player is dark itself, so it needs no page around it to be read (the launcher shows it alone).
const PLAYER = "@container bg-stage text-stage-ink";

// The poster is under the frame until the app's first picture; it goes once the frame has faded in over it.
const POSTER =
  "group-data-shown/screen:invisible group-data-shown/screen:transition-[visibility] group-data-shown/screen:delay-200 group-data-shown/screen:duration-0 motion-reduce:transition-none";

const FRAME =
  "relative z-2 size-full border-0 bg-[#111] transition-opacity duration-200 ease-out motion-reduce:transition-none data-waiting:pointer-events-none data-waiting:opacity-0";

const LAYER = "relative z-3 grid size-full place-items-center";

const SCRIM = "pointer-events-none absolute inset-0 z-0";

const SCRIMS = {
  soft: "bg-[radial-gradient(ellipse_at_center,rgba(0,0,0,0.45),rgba(0,0,0,0.15)_70%)]",
  half: "bg-black/55",
  dark: "bg-black/80",
} as const;

// The big start: the power button, over the poster
const START = "relative z-2 grid justify-items-center gap-3 p-6 text-center";

const START_BUTTON =
  "grid size-20 cursor-pointer place-items-center rounded-full border-0 bg-power text-white shadow-[0_0_0_8px_rgba(0,0,0,0.35),0_10px_30px_-6px_rgba(0,0,0,0.8)] transition-[transform,box-shadow] duration-(--t-fast) ease-out active:scale-95 motion-safe:animate-halo hover:animate-none hover:shadow-[0_0_0_10px_rgba(0,0,0,0.4),0_12px_34px_-6px_rgba(0,0,0,0.85)] [&_svg]:ml-[0.2rem] [&_svg]:size-8";

const START_LABEL = "text-md leading-[1.2] font-semibold [text-shadow:0_1px_12px_rgba(0,0,0,0.9)]";

const START_NOTE = "font-mono text-xs leading-[1.3] text-[#d8d4ca] [text-shadow:0_1px_8px_rgba(0,0,0,0.9)]";

// A state over the screen: starting, ended, crashed, cannot run
const STATE = "relative z-3 grid w-[min(30rem,88%)] gap-3 text-left";

const STATE_LABEL = "text-xs font-medium tracking-[0.04em] uppercase";

const STATE_TITLE = "text-lg leading-[1.25] font-semibold tracking-[-0.01em]";

const STATE_TEXT = "text-sm/[1.55] tracking-normal text-[#cfcabf]";

// Its buttons are faint on the dark, but the power one (data-power), and the copy button's too, which is not ours.
const STATE_ROW =
  "flex flex-wrap items-center gap-3 [&_:is(a,button):not([data-power])]:border-white/20 [&_:is(a,button):not([data-power])]:bg-white/6 [&_:is(a,button):not([data-power])]:text-white [&_:is(a,button):not([data-power]):hover]:border-white/20";

const STEPS = "grid gap-[0.45rem] text-sm leading-[1.3]";

const STEP =
  "grid grid-cols-[1rem_1fr_auto] items-center gap-2 text-[#8d887d] before:size-2 before:justify-self-center before:rounded-full before:border-[1.5px] before:border-current data-[state=done]:text-[#cfcabf] data-[state=done]:before:border-[#4fae74] data-[state=done]:before:bg-[#4fae74] data-[state=now]:text-white data-[state=now]:before:border-power data-[state=now]:before:bg-power motion-safe:data-[state=now]:before:animate-pulse-dot";

const TRACK = "relative h-1 overflow-hidden rounded-[2px] bg-[color-mix(in_oklab,currentColor_15%,transparent)]";

// How far is not known: a piece slides along, or with reduced motion the whole track is faintly lit.
const INDICATOR =
  "absolute inset-y-0 left-0 w-[30%] rounded-[inherit] bg-power motion-safe:animate-slide motion-reduce:w-full motion-reduce:opacity-40";

const LINE =
  "m-0 max-h-24 overflow-y-auto rounded-sm bg-white/6 px-[0.7rem] py-[0.6rem] font-mono text-[0.75rem] whitespace-pre-wrap text-[#cfcabf] [overflow-wrap:anywhere]";

// The hint goes by itself, as it is there to be read once: it fades out at the end of two and a half seconds.
const HINT =
  "pointer-events-none invisible absolute top-4 left-1/2 z-4 -translate-x-1/2 rounded-full bg-[rgba(20,20,20,0.85)] px-[0.9rem] py-[0.55rem] text-sm text-white opacity-0 transition-[opacity,visibility] delay-[2125ms] duration-[375ms] ease-linear starting:visible starting:opacity-100";

const TOAST =
  "rounded-md bg-ink px-4 py-[0.7rem] text-sm text-paper shadow-2 transition-[opacity,translate] duration-400 starting:translate-y-full starting:opacity-0";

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
  Refused: { what: Schema.Literals(["isolation", "webgpu", "jspi", "start", "absent"]) },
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
  start: {
    label: "Not this way here",
    title: (app: App) => `${app.title} cannot be played that way here.`,
    what: "This browser, or this computer’s graphics card, lacks something this way of playing it needs. Play starts it the usual way.",
    bar: "Not this way here",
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

    const button = (message: PlayerMessage, tone: "default" | "power" = "default") =>
      h.button
        .class(styled(tone, "md"))
        .attr("type", "button")
        .attr("data-power", tone === "power" ? "" : undefined)
        .on("click", message);

    // A button with words and no icon keeps its words in a narrow bar.
    const words = (message: PlayerMessage) => button(message).attr("data-words", "");

    const layer = (name: string, scrim: keyof typeof SCRIMS, ...children: View.Children<PlayerMessage, never>) =>
      h.div
        .key(name)
        .class(LAYER)
        .attr("data-layer", name)
        .children(h.div.class(SCRIM, SCRIMS[scrim]), ...children);

    const status = (light: "off" | "on" | "ok" | "bad", text: string) =>
      h.span.class(stageStatus).attr("role", "status").children(Light(h, light), text);

    const grow = h.span.class("flex-1");
    const first = app.needs_gpu ? "first picture" : "first line";

    const ready = () =>
      layer(
        "ready",
        "soft",
        h.div.class(START).children(
          h.button
            .ref(StartButton)
            .class(START_BUTTON)
            .attrs({ type: "button", "aria-label": `${verb} ${app.title}` })
            .on("click", PlayerMessage.ClickedStart())
            .children(PlayIcon(h)),
          h.span.class(START_LABEL).attr("aria-hidden", "true").children(`${verb} ${app.title}`),
          app.download !== null && h.span.class(START_NOTE).children(mb(app.download.bytes)),
        ),
      );

    const loading = (now: (typeof stepOrder)[number], bytes: number) =>
      layer(
        "loading",
        "dark",
        h.div.class(STATE).children(
          h.span.class(STATE_LABEL, "text-[#9a958a]").children(`Starting ${app.title}`),
          h.ol
            .class(STEPS)
            .attr("role", "list")
            .children(
              stepOrder.map((step, at) => {
                const place = at - stepOrder.indexOf(now);

                return h.li
                  .key(step)
                  .class(STEP)
                  .attr("data-state", place < 0 ? "done" : place === 0 ? "now" : "next")
                  .attr("aria-current", place === 0 ? "step" : undefined)
                  .children(
                    h.span(stepWords[step](app)),
                    h.span.class(num, "text-xs text-[#9a958a]").children(place === 0 && bytes > 0 ? mb(bytes) : ""),
                  );
              }),
            ),
          h.div
            .class("grid gap-2")
            .attrs({ "data-indeterminate": "", role: "progressbar", "aria-label": `Starting ${app.title}` })
            .children(h.div.class(TRACK).children(h.div.class(INDICATOR))),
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
                  .class(STATE, "justify-items-center text-center")
                  .children(
                    h.h3.class(STATE_TITLE).children(`${app.title} ${app.type === "game" ? "has ended" : "finished"}.`),
                    h.p.class(STATE_TEXT).children(`It ran for ${took(ms)}. ${app.saves ?? ""}`),
                    h.div
                      .class(STATE_ROW)
                      .children(button(PlayerMessage.ClickedStart(), "power").children(`${verb} again`)),
                  ),
              )
            : null,
        Crashed: ({ line, ms, report }) =>
          layer(
            "crashed",
            "dark",
            h.div
              .class(STATE)
              .attr("role", "alert")
              .children(
                h.span.class(STATE_LABEL, "text-[#ef6a5a]").children("Stopped unexpectedly"),
                h.h3.class(STATE_TITLE).children(`${app.title} stopped after ${took(ms)}.`),
                h.p
                  .class(STATE_TEXT)
                  .children(
                    "It is a fault of PISCO’s, not of your computer. Starting again may get past it; if it does not, the report says where it stopped.",
                  ),
                h.pre.class(LINE).children(line),
                h.div.class(STATE_ROW).children(
                  button(PlayerMessage.ClickedStart(), "power").children("Start again"),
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
              .class(STATE)
              .attr("role", "alert")
              .children(
                h.span.class(STATE_LABEL, "text-[#9a958a]").children(missing[what].label),
                h.h3.class(STATE_TITLE).children(missing[what].title(app)),
                h.p.class(STATE_TEXT).children(missing[what].what),
                h.div.class(STATE_ROW).children(
                  recording !== null && button(PlayerMessage.ClickedRecording(), "power").children("Watch a recording"),
                  h.props.place !== "computer" &&
                    h.a
                      .class(styled("default", "md"))
                      .attr("href", StoreRoute.Get.href({ search: { app: h.props.app.name } }))
                      .children("Run it on your computer"),
                ),
              ),
          ),
      });
    };

    const startAgain = (message: PlayerMessage) =>
      button(message).attr("aria-label", "Start again").children(RestartIcon(h));

    const cancel = () => [status("on", "Starting"), grow, words(PlayerMessage.ClickedCancel()).children("Cancel")];

    const bar = () => {
      if (phase === null) {
        return Stage.is("Recording")(stage)
          ? [
              status("off", `A recording, not ${app.title} itself`),
              grow,
              words(PlayerMessage.ClickedBack()).children("Back"),
            ]
          : [
              status("off", app.title),
              SystemDot(h, app),
              grow,
              app.download !== null && h.span.class(num).children(mb(app.download.bytes)),
            ];
      }

      return Phase.match(phase, {
        Opening: cancel,
        Loading: cancel,
        Leaving: ({ to }) => [status("on", to === "poster" ? "Stopping" : "Starting again")],
        Running: ({ firstMs, keyboard }) => [
          status("on", "Running"),
          h.span.class(num).children(`${first} at ${took(firstMs)}`),
          grow,
          app.needs_gpu &&
            h.span
              .class("inline-flex items-center gap-[0.5em]")
              .children(
                KeyboardIcon(h),
                h.span
                  .attr("data-keys-text", "")
                  .children(
                    keyboard === "app"
                      ? [
                          h.span
                            .class("@max-[54rem]:hidden")
                            .children("It has the keyboard. Hold ", h.kbd("Esc"), " to take it back"),
                          h.span.class("hidden @max-[54rem]:inline").children("Hold ", h.kbd("Esc"), ": keyboard back"),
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
            h.span.class(num).children(`${first} at ${took(firstMs)}, done at ${took(ms)}`),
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

    return h.div
      .class(PLAYER)
      .attr("data-player", "")
      .children(
        h.div
          .ref(Screen)
          .class(stageScreen)
          .attr("data-stage-screen", "")
          .attr("data-shown", shown || Stage.is("Recording")(stage) ? "" : undefined)
          .onMount(FollowFullScreen().pipe(Mount.map((full) => PlayerMessage.ChangedFullScreen({ full }))))
          .children(
            Poster(h, app, { corners: "none", class: POSTER }),
            Stage.is("Framed")(stage) &&
              h.iframe
                .key(`run-${stage.run}`)
                .ref(Frame)
                .class(FRAME, Phase.is("Ended")(stage.phase) && app.needs_gpu && "opacity-50")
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
                .class(FRAME)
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
              h.div
                .key("hint")
                .class(HINT)
                .attr("data-fs-hint", "")
                .children("Full screen. Hold ", h.kbd("Esc"), " to leave it."),
            h.div
              .key("notices")
              .class("absolute bottom-4 left-1/2 z-4 -translate-x-1/2")
              .attr("role", "status")
              .children(notice !== null && h.div.key(`${notice.id}`).class(TOAST).children(notice.text)),
          ),
        h.div
          .class(stageBar)
          .attr("data-stage-bar", "")
          .children(...bar()),
      );
  },
});

export const Player = PlayerNoDeps;
