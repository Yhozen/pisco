// SPDX-License-Identifier: GPL-2.0-or-later
// The catalogue, as docs/design/store/apps.html draws it. What a person looks for is in the address and nowhere else.
import { Schema } from "effect";
import { AsyncResult } from "effect/reactivity";
import { Command, Component, Head, Router, UiSchema } from "effect/ui";
import { Html, HtmlCommand, HtmlSubscription } from "effect/ui/html";
import type { CatalogueApp } from "../catalogue/app.ts";
import { find, isTest } from "../catalogue/browse.ts";
import { lastRead, ReadApps } from "../catalogue/Catalogue.ts";
import { KINDS, kindOf, systemsOf } from "../catalogue/words.ts";
import { AppCard } from "../components/AppCard.ts";
import { SearchIcon } from "../components/icons.ts";
import { KindMark } from "../components/marks.ts";
import { StoreRoute } from "../routes.ts";
import { Unreadable } from "./NotHere.ts";

const AppsRoute = StoreRoute.subset(["Apps"]);

const KindFilter = Schema.Literals(["all", "here", "free", "yours"]);

const TypeFilter = Schema.Literals(["all", "game", "program"]);

export const AppsPageMessage = UiSchema.TaggedEnum({
  PressedSlash: {},
  UpdatedSearch: { text: Schema.String },
  SelectedKind: { kind: KindFilter },
  SelectedType: { type: TypeFilter },
  ToggledSystem: { id: Schema.String },
  ClickedShowEveryApp: {},
});

const SearchBox = Html.ref("SearchBox", "input");

const chosen = (system: string | undefined): ReadonlyArray<string> => (system ?? "").split(",").filter(Boolean);

const toggled = (system: string | undefined, id: string): string | undefined => {
  const now = chosen(system);
  const next = now.includes(id) ? now.filter((other) => other !== id) : [...now, id];

  return next.join(",") || undefined;
};

export const AppsPageNoDeps = Html.component({
  name: "AppsPage",
  props: Schema.Struct({ route: AppsRoute }),
  model: Schema.Struct({}),
  message: AppsPageMessage,
  queries: { apps: { query: ReadApps, args: () => ({}) } },
}).make({
  init: () => ({}),
  update: ($, message) => {
    const look = (patch: Router.SearchPatch<typeof AppsRoute.Type>) =>
      $.run(Router.patchSearch(StoreRoute, $.props.route, patch).pipe(Command.asNoop));

    return AppsPageMessage.match(message, {
      PressedSlash: () => $.run(HtmlCommand.Focus.make({ ref: SearchBox }).pipe(Command.asNoop)),
      UpdatedSearch: ({ text }) => look({ q: text || undefined }),
      SelectedKind: ({ kind }) => look({ kind }),
      SelectedType: ({ type }) => look({ type }),
      ToggledSystem: ({ id }) => look({ system: toggled($.props.route.search.system, id) }),
      ClickedShowEveryApp: () => look({ q: undefined, kind: undefined, type: undefined, system: undefined }),
    });
  },
  subscriptions: () => [HtmlSubscription.shortcuts([{ key: "/", message: AppsPageMessage.PressedSlash() }])],
  head: () => [Head.title("Apps · PISCO")],
  view: (h) => {
    const { kind, q = "", system, type } = h.props.route.search;
    const systems = chosen(system);

    const toggle = (label: string, count: number, on: boolean, message: typeof AppsPageMessage.Type) =>
      h.button
        .key(label)
        .attrs({ type: "button", "aria-pressed": on ? "true" : "false" })
        .attr("data-pressed", on ? "" : undefined)
        .on("click", message)
        .children(label, " ", h.span.class("count").children(`${count}`));

    const filters = (apps: ReadonlyArray<CatalogueApp>) => {
      const counted = apps.filter((app) => !isTest(app));
      const count = (fits: (app: CatalogueApp) => boolean) => counted.filter(fits).length;

      return h.section
        .class("filters")
        .attr("aria-label", "Find an app")
        .children(
          h.div.class("filters__row").children(
            h.label.class("search").children(
              h.span.class("visually-hidden").children("Search apps"),
              SearchIcon(h),
              h.input
                .ref(SearchBox)
                .attrs({
                  id: "search",
                  type: "search",
                  placeholder: "Search by name, maker, year",
                  autocomplete: "off",
                  "aria-controls": "results",
                })
                .value(q)
                .on("input", ({ value }) => AppsPageMessage.UpdatedSearch({ text: value })),
              h.kbd.attr("aria-hidden", "true").children("/"),
            ),
            h.div
              .class("toggle-group")
              .attrs({ role: "group", "aria-label": "What it needs" })
              .children(
                toggle("All", counted.length, kind === "all", AppsPageMessage.SelectedKind({ kind: "all" })),
                (["here", "free", "yours"] as const).map((each) =>
                  toggle(
                    KINDS[each].label,
                    count((app) => kindOf(app) === each),
                    kind === each,
                    AppsPageMessage.SelectedKind({ kind: each }),
                  ),
                ),
              ),
            h.div
              .class("toggle-group")
              .attrs({ role: "group", "aria-label": "Games or programs" })
              .children(
                toggle("Everything", counted.length, type === "all", AppsPageMessage.SelectedType({ type: "all" })),
                toggle(
                  "Games",
                  count((app) => app.type === "game"),
                  type === "game",
                  AppsPageMessage.SelectedType({ type: "game" }),
                ),
                toggle(
                  "Programs",
                  count((app) => app.type === "program"),
                  type === "program",
                  AppsPageMessage.SelectedType({ type: "program" }),
                ),
              ),
          ),
          h.div.class("filters__row").children(
            h.span.class("t-label").children("Made for"),
            h.div
              .class("chips")
              .attrs({ role: "group", "aria-label": "Made for" })
              .children(
                systemsOf(apps).map(({ id, label }) =>
                  h.button
                    .key(id)
                    .class("chip", "system")
                    .attrs({
                      type: "button",
                      "data-system": id,
                      "aria-pressed": systems.includes(id) ? "true" : "false",
                    })
                    .attr("data-pressed", systems.includes(id) ? "" : undefined)
                    .on("click", AppsPageMessage.ToggledSystem({ id }))
                    .children(label),
                ),
              ),
          ),
        );
    };

    const results = (apps: ReadonlyArray<CatalogueApp>) => {
      const { groups, tests } = find(apps, { q, kind, type, systems });

      return h.div.attrs({ id: "results", "aria-live": "polite" }).children(
        groups.length === 0 &&
          h.p
            .key("empty")
            .class("empty")
            .children(
              "No app matches. ",
              h.button
                .class("button", "button--quiet")
                .attr("type", "button")
                .on("click", AppsPageMessage.ClickedShowEveryApp())
                .children("Show every app"),
            ),
        groups.flatMap((group) => [
          h.h2
            .key(`${group.kind}-title`)
            .class("group-title")
            .children(
              h.span.class("t-heading").children(KINDS[group.kind].long),
              h.span.class("t-small", "muted").children(KINDS[group.kind].what),
            ),
          h.div
            .key(group.kind)
            .class("app-grid")
            .children(group.apps.map((app) => AppCard(h, app))),
        ]),
        tests.length > 0 &&
          h.details
            .key("tests")
            .class("tests")
            .children(
              h.summary(
                h.span.class("t-heading").children("Test programs"),
                h.span
                  .class("t-small", "muted")
                  .children(
                    `${tests.length} small ${tests.length === 1 ? "program" : "programs"} that show a system works`,
                  ),
              ),
              h.div.class("app-grid").children(tests.map((app) => AppCard(h, app))),
            ),
      );
    };

    return h.div(
      h.header.class("cat-head").children(
        h.h1.class("t-title").children("Apps"),
        h.p.class("t-lede").children("Everything PISCO knows how to run, and what each one needs from you."),
        h.div
          .class("legend")
          .attrs({ role: "group", "aria-label": "What the marks mean" })
          .children(
            h.span(KindMark(h, "here"), " plays in this tab"),
            h.span(KindMark(h, "free"), " from its maker, built on your computer"),
            h.span(KindMark(h, "yours"), " you give PISCO the file"),
          ),
      ),
      AsyncResult.match(lastRead(h.queries.apps), {
        onInitial: () => h.p.class("empty").children("Reading the catalogue…"),
        onFailure: () => Unreadable(h),
        onSuccess: ({ value }) => h.div(filters(value), results(value)),
      }),
    );
  },
});

export const AppsPage = AppsPageNoDeps.pipe(Component.provide(ReadApps.layer));
