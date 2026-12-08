// SPDX-License-Identifier: GPL-2.0-or-later
// A build followed (S5, docs/design/store/build.html), at /build?job=<id>&app=<name>: the job's events from its
// first (GET /v1/jobs/<id>/events), so a page opened again, or opened from the library, follows the same build. The
// steps as BuildProgress draws them for the launcher too (@pisco-cloud/local), Stop, and Play when it is done.
import { Effect, Layer, Option, Schema, Stream } from "effect";
import { AsyncResult } from "effect/reactivity";
import { FetchHttpClient } from "effect/http";
import { Command, Component, Mount, UiSchema } from "effect/ui";
import { Html } from "effect/ui/html";
import { BuildProgress } from "@pisco-cloud/local/BuildProgress";
import { BuildSteps, ended, expect, step } from "@pisco-cloud/local/BuildSteps";
import { InstallEvent } from "@pisco-cloud/local/events";
import { Local } from "@pisco-cloud/local/Local";
import { ReadApp } from "../catalogue/Catalogue.ts";
import { verbOf } from "../catalogue/words.ts";
import { Poster, TitleCard } from "../components/Poster.ts";
import { StoreRoute } from "../routes.ts";
import { arrive, button, heading, label, muted, panel, row, small } from "../ui/style.ts";

// A card that says where a build is, or where the library is; the library draws it too. Its gap is the caller's.
const doneCard = `${panel} ${arrive}`;

// The steps a build from a person's file takes; one that does not come is dropped as a later one begins.
const FROM_A_FILE = ["compiler", "check", "unpack", "read", "compile", "system", "pack"];

// The last lines of what PISCO printed, as a terminal would show them.
const LOG_LINES = 200;

const Follow = UiSchema.TaggedEnum({
  Following: { stopping: Schema.Boolean },
  Done: { play: Schema.NullOr(Schema.String) },
  Stopped: {},
  Failed: { message: Schema.String },
  // The address names no job, or PISCO does not serve this page.
  Lost: { message: Schema.String },
});

export const BuildPageMessage = UiSchema.TaggedEnum({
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
    follow:
      $.props.job === null
        ? Follow.Lost({ message: "This address names no build." })
        : Follow.Following({ stopping: false }),
    build: expect(FROM_A_FILE),
    log: [],
  }),
  update: ($, message) => {
    const { follow, build, log } = $.model;
    const following = Follow.is("Following")(follow) ? follow : null;

    return BuildPageMessage.match(message, {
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

    const Side = Follow.match(model.follow, {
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
