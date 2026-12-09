// SPDX-License-Identifier: GPL-2.0-or-later
// Where a build in this tab starts (S6, docs/building-in-the-page.md#bp6-the-stores-s6): on an app's page, "Try
// building it in this tab (experiment)"; on /check, once the file is the right one, "Build it in this tab
// (experiment)", which keeps the file in this browser first; and "Play (built in this browser)" once it is built.
// The parent draws it only for an app the catalogue says is built in a tab. Where PISCO is on this computer it says
// nothing: PISCO builds it better. It says nothing until the browser has answered.
import { Effect, Layer, Schema } from "effect";
import { AsyncResult } from "effect/reactivity";
import { Command, Component, Mount, Router, UiSchema } from "effect/ui";
import { Html } from "effect/ui/html";
import { piscoHere } from "@pisco-cloud/local/probe";
import { isPhone, TabBuild } from "@pisco-cloud/local/TabBuild";
import { ReadBuilder } from "../catalogue/Catalogue.ts";
import { PlayIcon } from "../components/icons.ts";
import { PersonsFile } from "../file/browser.ts";
import { buildInTab } from "../pages/Build.ts";
import { StoreRoute } from "../routes.ts";
import { button, muted, small } from "../ui/style.ts";

const Offer = UiSchema.TaggedEnum({
  Silent: {},
  // `play`: the player's address for it, built in this browser already.
  // `building`: this tab builds it now.
  Offered: { supported: Schema.Boolean, play: Schema.NullOr(Schema.String), building: Schema.Boolean },
  Keeping: {},
  Failed: { message: Schema.String },
});

export const InTabMessage = UiSchema.TaggedEnum({
  ReadInTab: {
    pisco: Schema.Boolean,
    // A phone: rung 3 is not offered there.
    phone: Schema.Boolean,
    supported: Schema.Boolean,
    building: Schema.Boolean,
    play: Schema.NullOr(Schema.String),
  },
  ClickedBuild: {},
  KeptInput: {},
  FailedKeep: { message: Schema.String },
});

// What this computer and this browser have: PISCO, a browser that builds, the app built here.
export const ReadInTab = Mount.make(
  "ReadInTab",
  { args: { app: Schema.String, version: Schema.String } },
  (_: HTMLElement, { app, version }) =>
    Effect.gen(function* () {
      const tab = yield* TabBuild;
      const pisco = yield* piscoHere;
      const supported = yield* tab.supported;
      const built = supported ? yield* Effect.orElseSucceed(tab.built, () => []) : [];

      return InTabMessage.ReadInTab({
        pisco,
        phone: isPhone(),
        supported,
        building: (yield* tab.building) === app,
        play: built.find((b) => b.app === app && b.version === version)?.play ?? null,
      });
    }),
);

export class KeepDropped extends Command.Service<KeepDropped>()("store/in-tab/KeepDropped", {
  args: { file: PersonsFile, sha256: Schema.String },
  success: InTabMessage,
}) {
  static readonly layer = this.toLayer(
    Effect.map(
      TabBuild,
      (tab) =>
        ({ file, sha256 }) =>
          tab.keep({ file, sha256 }).pipe(
            Effect.match({
              onSuccess: () => InTabMessage.KeptInput(),
              onFailure: (error) => InTabMessage.FailedKeep({ message: error.message }),
            }),
          ),
    ),
  );
}

export const InTabNoDeps = Html.component({
  name: "InTab",
  props: Schema.Struct({
    app: Schema.String,
    // The file the person gave on /check (null on an app's page), and its sha256.
    file: Schema.NullOr(Schema.Struct({ file: PersonsFile, sha256: Schema.String })),
  }),
  model: Offer,
  message: InTabMessage,
  queries: { builder: { query: ReadBuilder, args: () => ({}) } },
  restore: false,
}).make({
  init: () => Offer.Silent(),
  update: ($, message) =>
    InTabMessage.match(message, {
      ReadInTab: ({ pisco, phone, supported, building, play }) =>
        pisco || phone ? $.set(Offer.Silent()) : $.set(Offer.Offered({ supported, play, building })),
      ClickedBuild: () => {
        const { file } = $.props;

        return file === null || !Offer.is("Offered")($.model)
          ? $
          : $.set(Offer.Keeping()).run(KeepDropped.make({ file: file.file, sha256: file.sha256 }));
      },
      KeptInput: () =>
        $.run(
          Router.push(
            StoreRoute,
            StoreRoute.Build({ search: { where: "web", app: $.props.app, input: $.props.file?.sha256 } }),
          ).pipe(Command.asNoop),
        ),
      FailedKeep: ({ message: why }) => $.set(Offer.Failed({ message: why })),
    }),
  view: (h, offer) => {
    const builder = AsyncResult.isSuccess(h.queries.builder) ? h.queries.builder.value : null;
    const { app, file } = h.props;
    const words = file === null ? "Try building it in this tab (experiment)" : "Build it in this tab (experiment)";
    const root = h.div.class("grid gap-3 empty:hidden").attr("aria-live", "polite");

    if (builder === null) {
      return root;
    }

    const note = h.p
      .class(small, muted)
      .children("Nothing to install: this browser builds it and keeps it. The tab stays open while it builds.");

    return root.onMount(ReadInTab({ app, version: builder.pisco })).children(
      Offer.match(offer, {
        Silent: () => null,
        Offered: ({ supported, play, building }) =>
          building
            ? h.a
                .key("building")
                .class(button("power", "lg"), "w-full")
                .attr("href", buildInTab(app))
                .children("Building in this tab: follow it")
            : [
                play !== null &&
                  h.a
                    .key("play")
                    .class(button("power", "lg"), "w-full [&>svg]:size-[1.1em]")
                    .attrs({ href: play, rel: "external" })
                    .children(PlayIcon(h), h.span("Play (built in this browser)")),
                // A browser that cannot build is told so on the build's page, with what it can do instead.
                play === null &&
                  (file === null || !supported
                    ? h.a.key("build").class(button()).attr("href", buildInTab(app, file?.sha256)).children(words)
                    : h.button
                        .key("build")
                        .class(button())
                        .attr("type", "button")
                        .on("click", InTabMessage.ClickedBuild())
                        .children(words)),
                play === null && h.div.key("note").children(note),
              ],
        Keeping: () => h.p.class(small).attr("role", "status").children("Keeping your file in this browser…"),
        Failed: ({ message: why }) => h.p.class(small).attr("role", "alert").children(why),
      }),
    );
  },
});

export const InTab = InTabNoDeps.pipe(Component.provide(Layer.mergeAll(KeepDropped.layer, ReadBuilder.layer)));
