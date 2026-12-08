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
import { dotOf, KindMark } from "../components/marks.ts";
import { StoreRoute } from "../routes.ts";
import { button, heading, label, muted, small, title } from "../ui/style.ts";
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

// Under the bar's width the filters do not stick, and a row of toggles or machines scrolls rather than wraps.
const SCROLLS = "max-desk:max-w-full max-desk:flex-nowrap max-desk:overflow-x-auto max-desk:[scrollbar-width:none]";

const TOGGLE_GROUP = `inline-flex flex-wrap gap-1 rounded-md bg-surface-2 p-[3px] ${SCROLLS}`;

const TOGGLE =
  "inline-flex cursor-pointer items-center gap-[0.45em] rounded-[7px] border-0 bg-transparent px-3 py-2 text-sm leading-none font-medium tracking-normal text-ink-2 transition-transform duration-(--t-press) ease-out active:scale-[0.97] data-pressed:bg-surface data-pressed:text-ink data-pressed:shadow-1 max-desk:flex-none";

// A machine to look for: a chip with its colour's dot.
const CHIP =
  "inline-flex cursor-pointer items-center gap-[0.45em] whitespace-nowrap rounded-full border border-rule bg-transparent px-[0.7rem] py-[0.45rem] text-sm leading-none font-medium tracking-normal text-ink-2 transition-transform duration-(--t-press) ease-out before:mr-[0.1em] before:size-[0.55em] before:flex-none before:rounded-full before:bg-(--dot) active:scale-[0.97] data-pressed:border-ink data-pressed:bg-surface data-pressed:text-ink max-desk:flex-none";

const APP_GRID = "grid grid-cols-[repeat(auto-fill,minmax(min(100%,15.5rem),1fr))] gap-x-6 gap-y-8";

// A heading: the words under the name are bold too, as the mock has them
const GROUP_TITLE = "mt-8 mb-4 flex items-baseline gap-3 font-semibold first:mt-0";

const EMPTY = "py-12 text-center text-muted";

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

    const toggle = (name: string, count: number, on: boolean, message: typeof AppsPageMessage.Type) =>
      h.button
        .key(name)
        .attrs({ type: "button", "aria-pressed": on ? "true" : "false" })
        .attr("data-pressed", on ? "" : undefined)
        .class(TOGGLE)
        .on("click", message)
        .children(
          name,
          " ",
          h.span.class("font-mono text-xs leading-none font-normal tracking-normal text-muted").children(`${count}`),
        );

    const filters = (apps: ReadonlyArray<CatalogueApp>) => {
      const counted = apps.filter((app) => !isTest(app));
      const count = (fits: (app: CatalogueApp) => boolean) => counted.filter(fits).length;

      return h.section
        .class(
          "sticky top-14 z-5 grid grid-cols-[minmax(0,1fr)] gap-4 border-t border-rule bg-paper pt-4 pb-6 max-desk:static",
        )
        .attr("aria-label", "Find an app")
        .children(
          h.div.class("flex flex-wrap items-center gap-x-4 gap-y-3 *:min-w-0").children(
            h.label
              .class(
                "relative max-w-[28rem] flex-1 [&>svg]:pointer-events-none [&>svg]:absolute [&>svg]:top-1/2 [&>svg]:left-3 [&>svg]:size-4 [&>svg]:-translate-y-1/2 [&>svg]:text-muted",
              )
              .children(
                h.span.class("sr-only").children("Search apps"),
                SearchIcon(h),
                h.input
                  .ref(SearchBox)
                  .class(
                    "h-10 w-full rounded-sm border border-rule-strong bg-surface pr-3 pl-9 text-md leading-none text-ink placeholder:text-muted",
                  )
                  .attrs({
                    id: "search",
                    type: "search",
                    placeholder: "Search by name, maker, year",
                    autocomplete: "off",
                    "aria-controls": "results",
                  })
                  .value(q)
                  .on("input", ({ value }) => AppsPageMessage.UpdatedSearch({ text: value })),
                h.kbd
                  .class("absolute top-1/2 right-[0.6rem] -translate-y-1/2 text-muted")
                  .attr("aria-hidden", "true")
                  .children("/"),
              ),
            h.div
              .class(TOGGLE_GROUP)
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
              .class(TOGGLE_GROUP)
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
          h.div.class("flex flex-wrap items-center gap-x-4 gap-y-3 *:min-w-0").children(
            h.span.class(label).children("Made for"),
            h.div
              .class(`flex flex-wrap gap-2 ${SCROLLS}`)
              .attrs({ role: "group", "aria-label": "Made for" })
              .children(
                systemsOf(apps).map(({ id, label }) =>
                  h.button
                    .key(id)
                    .class(CHIP, dotOf(id))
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
            .class(EMPTY)
            .children(
              "No app matches. ",
              h.button
                .class(button("quiet"))
                .attr("type", "button")
                .on("click", AppsPageMessage.ClickedShowEveryApp())
                .children("Show every app"),
            ),
        groups.flatMap((group) => [
          h.h2
            .key(`${group.kind}-title`)
            .class(GROUP_TITLE)
            .children(
              h.span.class(heading).children(KINDS[group.kind].long),
              h.span.class(small, muted).children(KINDS[group.kind].what),
            ),
          h.div
            .key(group.kind)
            .class(APP_GRID)
            .children(group.apps.map((app) => AppCard(h, app))),
        ]),
        tests.length > 0 &&
          h.details
            .key("tests")
            .class("group")
            .children(
              h.summary
                .class(
                  "mt-8 mb-4 flex cursor-pointer list-none items-baseline gap-3 before:inline-block before:text-muted before:transition-[rotate] before:duration-(--t-fast) before:ease-out before:content-['›'] group-open:before:rotate-90 [&::-webkit-details-marker]:hidden",
                )
                .children(
                  h.span.class(heading).children("Test programs"),
                  h.span
                    .class(small, muted)
                    .children(
                      `${tests.length} small ${tests.length === 1 ? "program" : "programs"} that show a system works`,
                    ),
                ),
              h.div.class(APP_GRID).children(tests.map((app) => AppCard(h, app))),
            ),
      );
    };

    return h.div(
      h.header.class("grid gap-3 pt-8 pb-6").children(
        h.h1.class(title).children("Apps"),
        // The lede's measure and colour, at the body's size
        h.p
          .class("max-w-[38em] text-md leading-[1.45] tracking-[-0.005em] text-ink-2")
          .children("Everything PISCO knows how to run, and what each one needs from you."),
        h.div
          .class(
            "flex flex-wrap gap-x-6 gap-y-2 text-xs tracking-normal text-muted *:inline-flex *:items-center *:gap-[0.45em]",
          )
          .attrs({ role: "group", "aria-label": "What the marks mean" })
          .children(
            h.span(KindMark(h, "here"), " plays in this tab"),
            h.span(KindMark(h, "free"), " from its maker, built on your computer"),
            h.span(KindMark(h, "yours"), " you give PISCO the file"),
          ),
      ),
      AsyncResult.match(lastRead(h.queries.apps), {
        onInitial: () => h.p.class(EMPTY).children("Reading the catalogue…"),
        onFailure: () => Unreadable(h),
        onSuccess: ({ value }) => h.div(filters(value), results(value)),
      }),
    );
  },
});

export const AppsPage = AppsPageNoDeps.pipe(Component.provide(ReadApps.layer));
