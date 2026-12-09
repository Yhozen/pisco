// SPDX-License-Identifier: GPL-2.0-or-later
// A build followed (S5, docs/design/store/build.html), at /build?job=<id>&app=<name>: the job's events from its
// first (GET /v1/jobs/<id>/events), so a page opened again, or opened from the library, follows the same build. The
// steps as BuildProgress draws them for the launcher too (@pisco-cloud/local), Stop, and Play when it is done.
import { Effect, Layer, Option, Schedule, Schema, Stream, Struct } from "effect";
import { AsyncResult } from "effect/reactivity";
import { FetchHttpClient } from "effect/http";
import { Command, Component, Mount, Router, UiSchema } from "effect/ui";
import { Html, HtmlFiles } from "effect/ui/html";
import { BuildProgress } from "@pisco-cloud/local/BuildProgress";
import { BuildSteps, ended, expect, step } from "@pisco-cloud/local/BuildSteps";
import { InstallEvent } from "@pisco-cloud/local/events";
import { playAddress } from "@pisco-cloud/local/kept";
import { Local } from "@pisco-cloud/local/Local";
import { oneAtATime, TabBuild, TabHere } from "@pisco-cloud/local/TabBuild";
import type { CatalogueApp, Input } from "../catalogue/app.ts";
import { ReadApp, ReadBuilder } from "../catalogue/Catalogue.ts";
import { aboutMinutes, fileSize, kindOf, mb, sentence, verbOf } from "../catalogue/words.ts";
import { CheckIcon, DropIcon, PlayIcon } from "../components/icons.ts";
import { Poster, TitleCard } from "../components/Poster.ts";
import { Drag, FollowDrag, PersonsFile, ReadFile } from "../file/browser.ts";
import { Reading } from "../file/fingerprint.ts";
import { StoreRoute } from "../routes.ts";
import { arrive, button, heading, label, muted, num, panel, row, small } from "../ui/style.ts";

// A card that says where a build is, or where the library is; the library draws it too. Its gap is the caller's.
const doneCard = `${panel} ${arrive}`;

// The steps a build from a person's file takes; one that does not come is dropped as a later one begins.
const FROM_A_FILE = ["compiler", "check", "unpack", "read", "compile", "system", "pack"];

// The last lines of what PISCO printed, as a terminal would show them.
const LOG_LINES = 200;

const Follow = UiSchema.TaggedEnum({
  // No job in the address, before the browser has it: the page made at build time is this, empty, as /build serves
  // ?where=web too.
  Opening: {},
  Following: { stopping: Schema.Boolean },
  Done: { play: Schema.NullOr(Schema.String) },
  Stopped: {},
  Failed: { message: Schema.String },
  // The address names no job, or PISCO does not serve this page.
  Lost: { message: Schema.String },
});

export const BuildPageMessage = UiSchema.TaggedEnum({
  FoundNoJob: {},
  ReceivedEvent: { event: InstallEvent },
  EndedEvents: {},
  FailedEvents: { message: Schema.String },
  ClickedStop: {},
  FoundPlay: { play: Schema.NullOr(Schema.String) },
});

export type BuildPageMessage = typeof BuildPageMessage.Type;

export class StopBuild extends Command.Service<StopBuild>()("store/build/StopBuild", { args: { job: Schema.String } }) {
  static readonly layer = this.toLayer(
    Effect.map(
      Local,
      (local) =>
        ({ job }) =>
          Effect.ignore(local.cancel(job)),
    ),
  );
}

// The player's address for the app just built (null: PISCO does not list it).
export class FindPlay extends Command.Service<FindPlay>()("store/build/FindPlay", {
  args: { app: Schema.String },
  success: BuildPageMessage,
}) {
  static readonly layer = this.toLayer(
    Effect.map(
      Local,
      (local) =>
        ({ app }) =>
          local.apps.pipe(
            Effect.map((apps) => Option.getOrNull(Option.fromNullishOr(apps.find((a) => a.name === app)?.play))),
            Effect.orElseSucceed(() => null),
            Effect.map((play) => BuildPageMessage.FoundPlay({ play })),
          ),
    ),
  );
}

// In the browser: the address names no job.
export const SayNoJob = Mount.make("SayNoJob", {}, (_: HTMLElement) => Effect.succeed(BuildPageMessage.FoundNoJob()));

// The job's events as PISCO writes them, while the page follows it.
export const FollowJob = Mount.makeStream("FollowJob", { args: { job: Schema.String } }, (_, { job }) =>
  Stream.unwrap(
    Effect.map(Local, (local) =>
      local.follow(job).pipe(
        Stream.map((event) => BuildPageMessage.ReceivedEvent({ event })),
        Stream.concat(Stream.succeed(BuildPageMessage.EndedEvents())),
        Stream.catch((error) => Stream.succeed(BuildPageMessage.FailedEvents({ message: error.message }))),
      ),
    ),
  ),
);

export const BuildPageNoDeps = Html.component({
  name: "BuildPage",
  props: Schema.Struct({ job: Schema.NullOr(Schema.String), app: Schema.NullOr(Schema.String) }),
  model: Schema.Struct({ follow: Follow, build: BuildSteps, log: Schema.Array(Schema.String) }),
  message: BuildPageMessage,
  queries: { app: { query: ReadApp, args: ({ props }) => ({ name: props.app ?? "" }) } },
  restore: false,
}).make({
  init: ($) => ({
    follow: $.props.job === null ? Follow.Opening() : Follow.Following({ stopping: false }),
    build: expect(FROM_A_FILE),
    log: [],
  }),
  update: ($, message) => {
    const { follow, build, log } = $.model;
    const following = Follow.is("Following")(follow) ? follow : null;

    return BuildPageMessage.match(message, {
      FoundNoJob: () => $.evolve({ follow: Follow.Lost({ message: "This address names no build." }) }),
      ReceivedEvent: ({ event }) => {
        const next = step(build, event);
        const lines = event.event === "log" ? [...log, event.text].slice(-LOG_LINES) : log;
        const now = $.evolve({ build: next, log: lines });

        if (following === null || event.event !== "job") {
          return now;
        }

        if (event.state === "done") {
          return now.evolve({ follow: Follow.Done({ play: null }) }).run(FindPlay.make({ app: event.app }));
        }

        if (event.state === "cancelled") {
          return now.evolve({ follow: Follow.Stopped() });
        }

        return event.state === "failed"
          ? now.evolve({ follow: Follow.Failed({ message: next.error ?? "The build stopped." }) })
          : now;
      },
      // The stream ended: after the job's last event, or before it, when the connection broke.
      EndedEvents: () =>
        following === null || ended(build)
          ? $
          : $.evolve({ follow: Follow.Failed({ message: "The connection to PISCO ended before the build did." }) }),
      FailedEvents: ({ message: why }) =>
        $.evolve({
          follow: Follow.Lost({
            message:
              why.includes("404") || why.includes("status")
                ? "PISCO does not know this build. It may have been started before PISCO did."
                : `PISCO did not answer: ${why}`,
          }),
        }),
      ClickedStop: () =>
        following === null || following.stopping || $.props.job === null
          ? $
          : $.evolve({ follow: Follow.Following({ stopping: true }) }).run(StopBuild.make({ job: $.props.job })),
      FoundPlay: ({ play }) => (Follow.is("Done")(follow) ? $.evolve({ follow: Follow.Done({ play }) }) : $),
    });
  },
  view: (h, model) => {
    const entry = AsyncResult.isSuccess(h.queries.app) ? h.queries.app.value : null;
    const title = entry?.title ?? h.props.app ?? "An app";
    const library = h.a.class(button()).attr("href", StoreRoute.Library.href()).children("Your library");

    if (Follow.is("Opening")(model.follow)) {
      return h.div.class("min-h-[60vh]").onMount(SayNoJob());
    }

    const Side = Follow.match(model.follow, {
      Opening: () => null,
      Following: ({ stopping }) =>
        h.div.class(doneCard, "gap-3").children(
          h.h2.class(heading).children("While it builds"),
          h.p
            .class(small)
            .children(
              "Its code is translated and compiled once, on this computer, so it runs in a browser without an emulator. Next time it starts at once.",
            ),
          h.p
            .class(small, muted)
            .children(
              `Nothing of ${title} is sent anywhere. Stopping is safe: what is done is kept, and building again starts from there.`,
            ),
          h.button
            .class(button())
            .attrs({ type: "button", disabled: stopping ? "" : undefined })
            .on("click", BuildPageMessage.ClickedStop())
            .children(stopping ? "Stopping…" : "Stop building"),
        ),
      Done: ({ play }) =>
        h.div
          .class(doneCard, "gap-4")
          .attr("role", "status")
          .children(
            h.h2.class(heading).children(`${title} is ready.`),
            h.p.class(small).children("It is in your library. The installer is no longer needed."),
            h.div.class(row).children(
              play !== null &&
                h.a
                  .class(button("power", "lg"))
                  .attrs({ href: play, rel: "external" })
                  .children(entry === null ? "Play" : verbOf(entry)),
              library,
            ),
          ),
      Stopped: () =>
        h.div
          .class(doneCard, "gap-4")
          .attr("role", "status")
          .children(
            h.h2.class(heading).children("Stopped."),
            h.p
              .class(small)
              .children("What was done is kept; nothing of it was installed. Building again starts from there."),
            h.div.class(row).children(library),
          ),
      Failed: ({ message: why }) =>
        h.div
          .class(doneCard, "gap-4")
          .children(
            h.h2.class(heading).children("It did not build."),
            h.p.class(small).attr("role", "alert").children(why),
            h.div.class(row).children(library),
          ),
      Lost: ({ message: why }) =>
        h.div
          .class(doneCard, "gap-4")
          .children(h.p.class(small).attr("role", "alert").children(why), h.div.class(row).children(library)),
    });

    const job = Follow.is("Following")(model.follow) ? h.props.job : null;
    const page = job === null ? h.div : h.div.onMount(FollowJob({ job }));

    return page
      .class("grid grid-cols-[minmax(0,1fr)_20rem] items-start gap-12 py-8 max-[60rem]:grid-cols-1 max-[60rem]:gap-8")
      .children(
        h.div.class("grid gap-10").children(
          h.div.class("grid grid-cols-[8rem_1fr] items-center gap-4 max-[36rem]:grid-cols-[5rem_1fr]").children(
            entry === null ? TitleCard(h, title, { corners: "sm" }) : Poster(h, entry, { corners: "sm" }),
            // Spaced by margins, not a grid's gap: the label is in a line of the body's height, as in the mock.
            h.div.class("[&>*+*]:mt-4").children(
              h.span.class(label).children(
                Follow.match(model.follow, {
                  Opening: () => "",
                  Following: () => "Building on this computer",
                  Done: () => "Built on this computer",
                  Stopped: () => "Stopped on this computer",
                  Failed: () => "A build on this computer",
                  Lost: () => "A build on this computer",
                }),
              ),
              h.h1.class("font-serif text-xl leading-[1.15] font-semibold").children(title),
              Follow.is("Following")(model.follow) &&
                h.p.class(small, muted).children("You can close this window: it goes on."),
            ),
          ),
          BuildProgress(h, model.build, title),
          model.log.length > 0 &&
            h.details.children(
              h.summary.class(small).children("What PISCO is printing"),
              h.pre
                .class(
                  "mt-3 max-h-64 overflow-auto rounded-sm border border-rule bg-surface p-3 font-mono text-xs leading-[1.55] whitespace-pre-wrap text-muted",
                )
                .children(model.log.join("\n")),
            ),
        ),
        h.aside.children(Side),
      );
  },
});

export const BuildPage = BuildPageNoDeps.pipe(
  Component.provide(
    Layer.mergeAll(StopBuild.layer, FindPlay.layer, ReadApp.layer).pipe(
      Layer.provideMerge(Local.layerHttp()),
      Layer.provide(FetchHttpClient.layer),
    ),
  ),
);

// ---- On the web: building in this tab (S6, docs/folded.md#bp6-store-s6) ----
// At /build?where=web&app=<name>&input=<sha256>: the builder of /play/<v>/builder/ in a worker (TabBuild, provided
// once for the whole store), its events drawn as a build on a computer is. The file is kept in this browser by its
// sha256 before the first step, and named in the address: a reload finds it, and offers to go on from what was kept.
// There is no job to lose here: the end, and Play, come from the builder.

// A build in a tab takes this many times a native build's time: Narbacular Drop, 166.3 s in headless Chrome with
// the builder's compiler (clang-wasm) against 121.8 s for `pisco build` on the same 4-core machine
// (docs/folded.md#bp4-clang-wasm). X0's YoWASP clang took 515 s to 210 s.
const TAB_RATIO = 166.3 / 121.8;

// A file dropped on the page, as it goes: its fingerprint read, then kept in this browser.
export const Dropping = UiSchema.TaggedEnum({
  Waiting: {},
  Reading: { file: PersonsFile, percent: Schema.Number },
  Keeping: { name: Schema.String, size: Schema.Number },
  Wrong: { name: Schema.String, size: Schema.Number, hex: Schema.String },
  Failed: { message: Schema.String },
});

export const InTab = UiSchema.TaggedEnum({
  // Asking this browser what it has.
  Looking: {},
  Unsupported: {},
  // Another tab of this browser builds: one at a time.
  Elsewhere: {},
  NoFile: { drop: Dropping, compiler: Schema.Boolean },
  // The cost, then Build it here. `resume`: a build of it stopped (a reload, or Stop), and what was done is kept.
  Ready: { compiler: Schema.Boolean, resume: Schema.Boolean },
  Following: { stopping: Schema.Boolean },
  Done: { play: Schema.String },
  Stopped: {},
  Failed: { message: Schema.String },
});

export const BuildInTabMessage = UiSchema.TaggedEnum({
  ReadTab: { here: TabHere },
  FailedLook: { message: Schema.String },
  ClickedBuild: {},
  ClickedStop: {},
  ReceivedEvent: { event: InstallEvent },
  EndedEvents: {},
  FailedEvents: { message: Schema.String },
  // The build this page came to follow had ended: what the browser has is asked again.
  FoundBuildEnded: {},
  // The other tab's build ended.
  FoundLockFree: {},
  Dragged: { drag: Drag },
  ClickedChoose: {},
  ChoseFiles: { files: Schema.Array(PersonsFile) },
  HeardReading: { reading: Reading },
  KeptInput: { sha256: Schema.String },
  FailedKeep: { message: Schema.String },
});

export type BuildInTabMessage = typeof BuildInTabMessage.Type;

// What this browser has for the build: whether it can, what is kept, the last build of the app.
export const LookInTab = Mount.make(
  "LookInTab",
  { args: { app: Schema.String, version: Schema.String, input: Schema.NullOr(Schema.String) } },
  (_: HTMLElement, args) =>
    Effect.flatMap(TabBuild, (tab) => tab.look(args)).pipe(
      Effect.match({
        onSuccess: (here) => BuildInTabMessage.ReadTab({ here }),
        onFailure: (error) => BuildInTabMessage.FailedLook({ message: error.message }),
      }),
    ),
);

// The build's events from its first: started, or followed when this tab builds it already. `run` counts the tries,
// so building again after a stop mounts it again.
export const FollowTabBuild = Mount.makeStream(
  "FollowTabBuild",
  { args: { app: Schema.String, version: Schema.String, input: Schema.NullOr(Schema.String), run: Schema.Number } },
  (_: HTMLElement, { app, version, input }) =>
    Stream.unwrap(
      Effect.map(TabBuild, (tab) =>
        tab.start({ app, version, input }).pipe(
          Stream.map((event) => BuildInTabMessage.ReceivedEvent({ event })),
          Stream.concat(Stream.succeed(BuildInTabMessage.EndedEvents())),
          Stream.catchTag("NotBuilding", () => Stream.succeed(BuildInTabMessage.FoundBuildEnded())),
          Stream.catch((error) => Stream.succeed(BuildInTabMessage.FailedEvents({ message: error.message }))),
        ),
      ),
    ),
);

// While another tab builds: asked again every 3 s, until that build ends.
export const WatchElsewhere = Mount.makeStream("WatchElsewhere", {}, (_: HTMLElement) =>
  Stream.unwrap(
    Effect.map(TabBuild, (tab) =>
      Stream.fromEffectSchedule(tab.elsewhere, Schedule.spaced("3 seconds")).pipe(
        Stream.filter((held) => !held),
        Stream.take(1),
        Stream.map(() => BuildInTabMessage.FoundLockFree()),
      ),
    ),
  ),
);

export class StopTabBuild extends Command.Service<StopTabBuild>()("store/build/StopTabBuild", {}) {
  static readonly layer = this.toLayer(Effect.map(TabBuild, (tab) => () => tab.stop));
}

// The file, kept in this browser by its sha256, where the builder looks for it.
export class KeepInput extends Command.Service<KeepInput>()("store/build/KeepInput", {
  args: { file: PersonsFile, sha256: Schema.String },
  success: BuildInTabMessage,
}) {
  static readonly layer = this.toLayer(
    Effect.map(
      TabBuild,
      (tab) =>
        ({ file, sha256 }) =>
          tab.keep({ file, sha256 }).pipe(
            Effect.match({
              onSuccess: () => BuildInTabMessage.KeptInput({ sha256 }),
              onFailure: (error) => BuildInTabMessage.FailedKeep({ message: error.message }),
            }),
          ),
    ),
  );
}

// The file the person drops: the app's first that the recipe does not build (an app built in a tab has one).
export const droppedInput = (app: CatalogueApp | null): Input | null =>
  app?.inputs.find(({ how }) => how !== "built") ?? null;

// The address of a build in this tab.
export const buildInTab = (app: string, input?: string): string =>
  StoreRoute.Build.href({ search: input === undefined ? { where: "web", app } : { where: "web", app, input } });

const tabMinutes = (app: CatalogueApp): string =>
  app.build === null
    ? "A few minutes."
    : `${sentence(aboutMinutes(app.build.seconds * TAB_RATIO))} An estimate, from the time it takes on a computer.`;

const fromWhom = (app: CatalogueApp): string =>
  kindOf(app) === "free" ? `Free from ${app.publisher ?? app.maker}` : "From your copy";

const COST = "grid gap-[0.45rem] text-sm/[1.55]";

const COST_ITEM =
  "grid grid-cols-[1rem_1fr] gap-2 text-ink-2 [&>svg]:mt-[0.2rem] [&>svg]:size-4 [&>svg]:text-level-plays";

const DROP =
  "grid place-items-center gap-3 rounded-lg border-[1.5px] border-dashed border-rule-strong bg-surface px-6 py-10 text-center transition-[border-color,background-color] duration-(--t-fast) ease-out data-drag-over:border-power data-drag-over:bg-[color-mix(in_oklab,var(--color-power)_5%,var(--color-surface))]";

export const BuildInTabNoDeps = Html.component({
  name: "BuildInTab",
  props: Schema.Struct({ app: Schema.NullOr(Schema.String), input: Schema.NullOr(Schema.String) }),
  model: Schema.Struct({
    tab: InTab,
    build: BuildSteps,
    log: Schema.Array(Schema.String),
    over: Schema.Boolean,
    run: Schema.Number,
  }),
  message: BuildInTabMessage,
  queries: {
    app: { query: ReadApp, args: ({ props }) => ({ name: props.app ?? "" }) },
    builder: { query: ReadBuilder, args: () => ({}) },
  },
  restore: false,
}).make({
  init: () => ({ tab: InTab.Looking(), build: expect(FROM_A_FILE), log: [], over: false, run: 0 }),
  update: ($, message) => {
    const { tab, build, log, run } = $.model;
    const entry = AsyncResult.isSuccess($.queries.app) ? $.queries.app.value : null;
    const builder = AsyncResult.isSuccess($.queries.builder) ? $.queries.builder.value : null;
    const following = InTab.is("Following")(tab) ? tab : null;
    const noFile = InTab.is("NoFile")(tab) ? tab : null;
    const drop = noFile?.drop ?? null;

    const dropped = (next: typeof Dropping.Type, compiler = noFile?.compiler ?? false) =>
      $.evolve({ tab: InTab.NoFile({ drop: next, compiler }) });

    const take = (files: ReadonlyArray<File>) => {
      const [file] = files;

      if (file === undefined || drop === null || Dropping.is("Keeping")(drop)) {
        return $.evolve({ over: false });
      }

      return dropped(Dropping.Reading({ file, percent: 0 }))
        .evolve({ over: false })
        .run(ReadFile.make({ file }).pipe(Command.map((reading) => BuildInTabMessage.HeardReading({ reading }))));
    };

    return BuildInTabMessage.match(message, {
      ReadTab: ({ here }) => {
        if (!here.supported) {
          return $.evolve({ tab: InTab.Unsupported() });
        }

        if (here.running) {
          return $.evolve({ tab: InTab.Following({ stopping: false }), run: run + 1 });
        }

        if (here.elsewhere) {
          return $.evolve({ tab: InTab.Elsewhere() });
        }

        const stopped = here.last?.state === "interrupted" || here.last?.state === "cancelled";

        if (here.built !== null && !stopped) {
          return $.evolve({ tab: InTab.Done({ play: here.built.play }) });
        }

        return here.input
          ? $.evolve({ tab: InTab.Ready({ compiler: here.compiler, resume: stopped }) })
          : dropped(Dropping.Waiting(), here.compiler);
      },
      FailedLook: ({ message: why }) => $.evolve({ tab: InTab.Failed({ message: why }) }),
      ClickedBuild: () =>
        (InTab.is("Ready")(tab) || InTab.is("Stopped")(tab) || InTab.is("Failed")(tab)) && $.props.input !== null
          ? $.evolve({ tab: InTab.Following({ stopping: false }), build: expect(FROM_A_FILE), log: [], run: run + 1 })
          : $,
      ClickedStop: () =>
        following === null || following.stopping
          ? $
          : $.evolve({ tab: InTab.Following({ stopping: true }) }).run(StopTabBuild.make()),
      ReceivedEvent: ({ event: said }) => {
        // The input's id ("program") under the check step says nothing to a person.
        const event = said.event === "step" ? Struct.omit(said, ["input"]) : said;
        const next = step(build, event);
        const lines = event.event === "log" ? [...log, event.text].slice(-LOG_LINES) : log;
        const now = $.evolve({ build: next, log: lines });

        if (following === null || event.event !== "job") {
          return now;
        }

        if (event.state === "done") {
          return now.evolve({ tab: InTab.Done({ play: playAddress(event.app, builder?.pisco ?? "") }) });
        }

        if (event.state === "cancelled") {
          return now.evolve({ tab: InTab.Stopped() });
        }

        return event.state === "failed"
          ? now.evolve({ tab: InTab.Failed({ message: next.error ?? "The build stopped." }) })
          : now;
      },
      // The stream ended: after the build's last event, or before it, when the builder broke.
      EndedEvents: () =>
        following === null || ended(build)
          ? $
          : $.evolve({ tab: InTab.Failed({ message: "The builder ended before the build did." }) }),
      FailedEvents: ({ message: why }) => $.evolve({ tab: InTab.Failed({ message: why }) }),
      FoundBuildEnded: () =>
        following === null ? $ : $.evolve({ tab: InTab.Looking(), build: expect(FROM_A_FILE), log: [] }),
      FoundLockFree: () => (InTab.is("Elsewhere")(tab) ? $.evolve({ tab: InTab.Looking() }) : $),
      Dragged: ({ drag }) =>
        Drag.match(drag, {
          Entered: () => $.evolve({ over: true }),
          Left: () => $.evolve({ over: false }),
          Dropped: ({ files }) => take(files),
        }),
      ClickedChoose: () => $.run(HtmlFiles.pick(({ files }) => BuildInTabMessage.ChoseFiles({ files }))),
      ChoseFiles: ({ files }) => take(files),
      HeardReading: ({ reading }) => {
        if (drop === null || !Dropping.is("Reading")(drop)) {
          return $;
        }

        const { file } = drop;
        const { name, size } = file;

        return Reading.match(reading, {
          Read: ({ percent }) => dropped(Dropping.Reading({ file, percent })),
          Failed: () =>
            dropped(Dropping.Failed({ message: `${name} could not be read. It may be a folder, or it was moved.` })),
          Done: ({ hex }) =>
            (droppedInput(entry)?.sha256 ?? []).includes(hex)
              ? dropped(Dropping.Keeping({ name, size })).run(KeepInput.make({ file, sha256: hex }))
              : dropped(Dropping.Wrong({ name, size, hex })),
        });
      },
      // The address names the file now: a reload finds it.
      KeptInput: ({ sha256 }) =>
        $.props.app === null
          ? $
          : $.run(
              Router.replace(
                StoreRoute,
                StoreRoute.Build({ search: { where: "web", app: $.props.app, input: sha256 } }),
              ).pipe(Command.asNoop),
            ),
      FailedKeep: ({ message: why }) => dropped(Dropping.Failed({ message: why })),
    });
  },
  view: (h, model) => {
    const entry = AsyncResult.isSuccess(h.queries.app) ? h.queries.app.value : null;
    const builder = AsyncResult.isSuccess(h.queries.builder) ? h.queries.builder.value : null;
    const loaded = AsyncResult.isSuccess(h.queries.app) && AsyncResult.isSuccess(h.queries.builder);
    const title = entry?.title ?? h.props.app ?? "An app";
    const input = droppedInput(entry);
    const offered = entry !== null && builder !== null && entry.in_tab === true && input !== null;
    const { tab } = model;

    const getPisco = h.a
      .class(button("primary"))
      .attr("href", StoreRoute.Get.href({ search: entry === null ? {} : { app: entry.name } }))
      .children("Get PISCO");

    const appPage =
      entry !== null &&
      h.a
        .class(button())
        .attr("href", StoreRoute.App.href({ params: { name: entry.name } }))
        .children(`${title}’s page`);

    const cost = (compiler: boolean) =>
      h.ul
        .class(COST)
        .attrs({ role: "list", "aria-label": "What it takes" })
        .children(
          [
            compiler || builder === null
              ? "Nothing to fetch: the compiler is kept in this browser already."
              : `About ${mb(builder.bytes)} fetched once, for the compiler, and kept by this browser.`,
            "Up to 7 GB of memory while it builds: about 2.5 GB for a small app, more for a large game.",
            entry === null ? "A few minutes." : tabMinutes(entry),
            "Keep this tab open while it builds.",
            `${title} is kept in this browser only, unless the browser needs the space.`,
            "Your file goes nowhere: it is read here, in this tab.",
          ].map((line) => h.li.key(line).class(COST_ITEM).children(CheckIcon(h), h.span(line))),
        );

    const Drop = (dropping: typeof Dropping.Type) => {
      const get = input === null ? undefined : entry?.get?.[input.id];

      return h.div
        .class(DROP)
        .attrs({ "data-drag-over": model.over ? "" : undefined, role: "group", "aria-label": "Give it your file" })
        .onMount(FollowDrag().pipe(Mount.map((drag) => BuildInTabMessage.Dragged({ drag }))))
        .children(
          DropIcon(h),
          h.span
            .class("text-lg/[1.3] font-semibold tracking-[-0.01em]")
            .children(
              "Drop ",
              h.span.class(num, "wrap-anywhere").children(input?.file ?? "the file"),
              input?.size === null || input?.size === undefined ? " here" : ` (${fileSize(input.size)}) here`,
            ),
          h.button
            .class(button("primary"))
            .attr("type", "button")
            .on("click", BuildInTabMessage.ClickedChoose())
            .children("Choose the file"),
          get !== undefined &&
            h.p
              .class(small, muted)
              .children(
                sentence(get.how),
                get.page !== null && [" ", h.a.attr("href", get.page).children(`See ${new URL(get.page).hostname}`)],
              ),
          h.p
            .class(small, muted)
            .attr("aria-live", "polite")
            .children(
              Dropping.match(dropping, {
                Waiting: () => "It is read in this tab and kept in this browser. It is never sent anywhere.",
                Reading: ({ file, percent }) => `Reading ${file.name}: ${percent}%`,
                Keeping: ({ name }) => `${name} is the right file. Keeping it in this browser…`,
                Wrong: ({ name, size, hex }) =>
                  h.span
                    .attr("role", "alert")
                    .children(
                      `${name}, ${fileSize(size)}, is not the file ${title} is built from (its fingerprint is ${hex.slice(0, 12)}…). It may be another version, or a download that did not finish.`,
                    ),
                Failed: ({ message: why }) => h.span.attr("role", "alert").children(why),
              }),
            ),
        );
    };

    const Side = InTab.match(tab, {
      Looking: () => null,
      Unsupported: () => null,
      Elsewhere: () => null,
      NoFile: ({ compiler }) =>
        h.div
          .class(doneCard, "gap-4")
          .children(
            h.h2.class(heading).children("Building in this tab"),
            h.p.class(small, muted).children("An experiment. Once your file is here, this is what it takes:"),
            cost(compiler),
          ),
      Ready: ({ compiler, resume }) =>
        h.div.class(doneCard, "gap-4").children(
          h.h2.class(heading).children(resume ? "Go on building" : "Build it in this tab"),
          resume &&
            h.p
              .class(small)
              .attr("role", "status")
              .children(
                "The last build stopped before it ended. What was done is kept; building again starts from there.",
              ),
          cost(compiler),
          h.button
            .class(button("power", "lg"), "w-full")
            .attr("type", "button")
            .on("click", BuildInTabMessage.ClickedBuild())
            .children(resume ? "Go on building" : "Build it here"),
          h.p.class(small, muted).children("Or build it on your computer with PISCO: the window can close."),
        ),
      Following: ({ stopping }) =>
        h.div.class(doneCard, "gap-3").children(
          h.h2.class(heading).children("Keep this tab open"),
          h.p
            .class(small)
            .children(
              "Its code is translated and compiled here, in this tab, so it runs in this browser without an emulator. You can use other pages of this site while it builds.",
            ),
          h.p
            .class(small, muted)
            .children(`Nothing of ${title} is sent anywhere. Stopping is safe: what is done is kept.`),
          h.button
            .class(button())
            .attrs({ type: "button", disabled: stopping ? "" : undefined })
            .on("click", BuildInTabMessage.ClickedStop())
            .children(stopping ? "Stopping…" : "Stop building"),
        ),
      Done: ({ play }) =>
        h.div
          .class(doneCard, "gap-4")
          .attr("role", "status")
          .children(
            h.h2.class(heading).children(`${title} is ready.`),
            h.p.class(small).children("It is kept in this browser, for this site. The installer is no longer needed."),
            h.div.class(row).children(
              h.a
                .class(button("power", "lg"))
                .attrs({ href: play, rel: "external" })
                .children(PlayIcon(h), h.span(entry === null ? "Play" : verbOf(entry))),
              h.a.class(button()).attr("href", StoreRoute.Library.href()).children("Built in this browser"),
            ),
          ),
      Stopped: () =>
        h.div
          .class(doneCard, "gap-4")
          .attr("role", "status")
          .children(
            h.h2.class(heading).children("Stopped."),
            h.p.class(small).children("What was done is kept; building again starts from there."),
            h.div
              .class(row)
              .children(
                h.button
                  .class(button("primary"))
                  .attr("type", "button")
                  .on("click", BuildInTabMessage.ClickedBuild())
                  .children("Go on building"),
              ),
          ),
      Failed: ({ message: why }) =>
        h.div
          .class(doneCard, "gap-4")
          .children(
            h.h2.class(heading).children("It did not build."),
            h.p.class(small).attr("role", "alert").children(why),
            h.div
              .class(row)
              .children(
                h.props.input !== null &&
                  h.button
                    .class(button())
                    .attr("type", "button")
                    .on("click", BuildInTabMessage.ClickedBuild())
                    .children("Try again"),
                getPisco,
              ),
          ),
    });

    const where = InTab.match(tab, {
      Looking: () => "Building in this tab · experiment",
      Unsupported: () => "Building in this tab · experiment",
      Elsewhere: () => "Building in this tab · experiment",
      NoFile: () => "Building in this tab · experiment",
      Ready: () => "Building in this tab · experiment",
      Following: () => "Building in this tab · experiment",
      Done: () => "Built in this browser",
      Stopped: () => "Stopped in this tab",
      Failed: () => "A build in this tab",
    });

    const Head = h.div
      .class("grid grid-cols-[8rem_1fr] items-center gap-4 max-[36rem]:grid-cols-[5rem_1fr]")
      .children(
        entry === null ? TitleCard(h, title, { corners: "sm" }) : Poster(h, entry, { corners: "sm" }),
        h.div
          .class("[&>*+*]:mt-4")
          .children(
            h.span.class(label).children(where),
            h.h1.class("font-serif text-xl leading-[1.15] font-semibold").children(title),
            h.p
              .class(small, muted)
              .children(
                entry === null ? "" : `${fromWhom(entry)} · `,
                InTab.is("Done")(tab) ? "kept in this browser" : "keep this tab open",
              ),
          ),
      );

    const words = { done: `${title} is built in this browser.`, list: `Building ${title}` };
    const progress = BuildProgress(h, model.build, title, words);
    // Before it starts: the steps alone, without a head that would say it waits.
    const steps = BuildProgress(h, model.build, title, { ...words, head: false });

    const Main = InTab.match(tab, {
      Looking: () => [h.p.key("looking").class(muted).children("Looking at what this browser keeps…"), steps],
      Unsupported: () => [
        h.div
          .key("unsupported")
          .class(doneCard, "gap-4")
          .children(
            h.p
              .attr("role", "alert")
              .children(
                "This browser cannot build apps here. Chrome, Edge or Firefox on a computer can, and so can PISCO on your computer.",
              ),
            h.div.class(row).children(getPisco, appPage),
          ),
      ],
      Elsewhere: () => [
        h.div
          .key("elsewhere")
          .class(doneCard, "gap-4")
          .onMount(WatchElsewhere())
          .children(h.p.attr("role", "status").children(oneAtATime)),
        steps,
      ],
      NoFile: ({ drop }) => [Drop(drop), steps],
      Ready: () => [steps],
      Following: () => [progress],
      Done: () => [progress],
      Stopped: () => [progress],
      Failed: () => [progress],
    });

    const notOffered = (why: string) =>
      h.div
        .class("grid gap-6 py-8")
        .children(
          Head,
          h.div
            .class(doneCard, "gap-4")
            .children(h.p.attr("role", "alert").children(why), h.div.class(row).children(getPisco, appPage)),
        );

    if (h.props.app === null) {
      return notOffered("This address names no app.");
    }

    if (loaded && !offered) {
      return notOffered(`${title} is not built in a tab on this site. With PISCO on your computer, it is.`);
    }

    const version = builder?.pisco ?? null;
    const input_ = h.props.input;
    const app = h.props.app;

    const page =
      version === null
        ? h.div
        : InTab.is("Looking")(tab)
          ? h.div.onMount(LookInTab({ app, version, input: input_ }))
          : InTab.is("Following")(tab)
            ? h.div.onMount(FollowTabBuild({ app, version, input: input_, run: model.run }))
            : h.div;

    // Two columns: the steps, then what is printed, at the left; the card at the right, over both rows. In one column
    // (a narrow window) the card comes before what is printed.
    return page
      .class(
        "grid grid-cols-[minmax(0,1fr)_20rem] items-start gap-x-12 gap-y-10 py-8 max-[60rem]:grid-cols-1 max-[60rem]:gap-8",
      )
      .children(
        h.div.class("grid gap-10").children(Head, Main),
        h.aside.class("row-span-2").children(Side),
        model.log.length > 0 &&
          h.details.children(
            h.summary.class(small).children("What PISCO is printing"),
            h.pre
              .class(
                "mt-3 max-h-64 overflow-auto rounded-sm border border-rule bg-surface p-3 font-mono text-xs leading-[1.55] whitespace-pre-wrap text-muted",
              )
              .children(model.log.join("\n")),
          ),
      );
  },
});

// The Commands' own Layers; TabBuild is the store's, provided once (entry.client.ts).
export const BuildInTab = BuildInTabNoDeps.pipe(
  Component.provide(Layer.mergeAll(StopTabBuild.layer, KeepInput.layer, ReadApp.layer, ReadBuilder.layer)),
);
