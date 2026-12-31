// SPDX-License-Identifier: GPL-2.0-or-later
// An app's page, as docs/design/store/app.html draws it. Every fact on it is the catalogue's: one it does not have is
// left out.
import { Match, Schema } from "effect";
import { AsyncResult } from "effect/reactivity";
import type { View } from "effect/ui";
import { Component, Head } from "effect/ui";
import { Html, HtmlHead } from "effect/ui/html";
import type { CatalogueApp, Input } from "../catalogue/app.ts";
import { lastRead, ReadApp } from "../catalogue/Catalogue.ts";
import type { Kind } from "../catalogue/words.ts";
import {
  aboutMinutes,
  KINDS,
  kindOf,
  LEVELS,
  mb,
  sentence,
  shortMinutes,
  systemOf,
  verbOf,
} from "../catalogue/words.ts";
import { CommandLine, Copied, CopyButton } from "../components/CopyButton.ts";
import { CheckIcon } from "../components/icons.ts";
import { KindBadge, LevelMeter, SystemDot } from "../components/marks.ts";
import { Poster } from "../components/Poster.ts";
import { InTab } from "../local/InTab.ts";
import { PlayOnComputer } from "../local/PlayOnComputer.ts";
import { Player } from "../player/Player.ts";
import { release } from "../release/current.ts";
import { startLine } from "../release/release.ts";
import { StoreRoute } from "../routes.ts";
import { button, label, muted, num, panel, prose, small } from "../ui/style.ts";
import { NotFound, Unreadable } from "./NotHere.ts";

const repository = "https://github.com/Yhozen/pisco";

// A box in the side column. Its words are a little smaller and softer than the page's, the muted ones too.
const PANEL = `${panel} gap-4`;

const PANEL_HEAD = "text-md/[1.3] font-semibold";

const PANEL_TEXT = "text-sm/[1.55] text-ink-2";

const PANEL_SMALL = "text-sm text-ink-2";

// A section of the page under the stage, and one of the side column under its panels.
const SECTION = "border-t border-rule py-6";

const SIDE_SECTION = "border-t border-rule pt-4 pb-6";

const SECTION_HEAD = "mb-3 text-lg/[1.3] font-semibold tracking-[-0.01em]";

const FACTS = "grid grid-cols-[minmax(7rem,max-content)_1fr] text-sm/[1.55]";

// What the bar under the picture says of an app that does not start here.
const barWords: Record<Exclude<Kind, "here">, string> = {
  free: "Built on your computer, once",
  yours: "Built from your copy, on your computer",
  later: KINDS.later.what,
};

const Stage = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const kind = kindOf(app);

  // Always dark, as a screen is. The player draws its own screen and bar inside.
  return h.section
    .class("@container relative overflow-hidden rounded-lg bg-stage text-stage-ink shadow-2")
    .attr("aria-label", app.title)
    .children(
      app.play === null
        ? [
            h.div
              .key("screen")
              .class("relative grid aspect-[16/10] place-items-center")
              .children(Poster(h, app, { corners: "none" })),
            h.div
              .key("bar")
              .class(
                "flex min-h-11 flex-wrap items-center gap-3 border-t border-white/8 px-3 py-2 text-xs text-stage-muted",
              )
              .children(
                h.span
                  .class("inline-flex items-center gap-[0.5em] text-stage-ink")
                  .children(
                    h.span.class("size-2 flex-none rounded-full bg-[#5d5a54]"),
                    kind === "here" ? app.title : barWords[kind],
                  ),
                kind === "here" && SystemDot(h, app),
              ),
          ]
        : Player(h, { key: "player", props: { app, play: app.play } }),
    );
};

const bigNumber = <M>(h: Html.H<M>, name: string, value: string) =>
  h.div
    .key(name)
    .class("grid gap-[0.2rem]")
    .children(
      h.span.class(label).children(name),
      h.span.class("font-mono text-xl leading-none font-medium tracking-[-0.02em]").children(value),
    );

const fileName = <M>(h: Html.H<M>, { file, size }: Input) => [
  h.span.class(num, small).children(file),
  size !== null && ` (${mb(size)})`,
];

const GetPisco = <M>(h: Html.H<M>, app: CatalogueApp) =>
  h.a
    .class(small)
    .attr("href", StoreRoute.Get.href({ search: { app: app.name } }))
    .children("Get PISCO: one line in a terminal");

const HerePanel = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const { download, measured } = app;
  const first = measured?.first_seconds ?? null;
  const start = startLine(release, app);

  return [
    h.div
      .key("here")
      .class(PANEL, "[&>button]:w-full")
      .children(
        h.h2.class(PANEL_HEAD).children(`${verbOf(app)} it here`),
        h.p
          .class(PANEL_TEXT)
          .children(
            app.play === null
              ? "It is not on this site yet. With PISCO installed, it runs on your computer."
              : "It runs in this browser. Nothing is fetched before you start it.",
          ),
        (download !== null || first !== null) &&
          h.div
            .class("grid grid-cols-2 gap-3")
            .children(
              download !== null && bigNumber(h, "Download", mb(download.bytes)),
              first !== null && bigNumber(h, app.needs_gpu ? "First picture" : "First line", `${first.toFixed(1)} s`),
            ),
        measured !== null &&
          first !== null &&
          h.p
            .class(PANEL_SMALL)
            .children(
              `Measured on ${measured.date} with ${measured.host}: ${measured.machine.cpu}, ${measured.machine.cores} cores, ${measured.machine.os}.`,
            ),
        download !== null && h.p.class(PANEL_SMALL).children(`Sent compressed, the download is ${mb(download.gzip)}.`),
        CopyButton(h, {
          key: "share",
          props: {
            label: "Copy the link to share",
            what: Copied.Address({ path: StoreRoute.App.href({ params: { name: app.name } }) }),
          },
        }),
      ),
    h.div
      .key("computer")
      .class(PANEL)
      .children(
        h.h2.class(PANEL_HEAD).children("On your computer"),
        h.p
          .class(PANEL_TEXT)
          .children("With PISCO installed, it runs without this site, and keeps its saves in a folder of yours."),
        app.install !== null && CommandLine(h, app.install),
        start !== null && CommandLine(h, start),
        GetPisco(h, app),
      ),
  ];
};

// With nothing installed, for an app the builder in the page builds: this browser builds it (S6).
const TryInTab = <M>(h: Html.H<M>, app: CatalogueApp) =>
  app.in_tab === true && InTab(h, { key: "in-tab", props: { app: app.name, file: null } });

const FreePanel = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const from = app.publisher ?? app.maker;
  const fetched = app.inputs.filter(({ how }) => how === "publisher");
  const sizes = fetched.flatMap(({ size }) => (size === null ? [] : [size]));
  const pages = fetched.flatMap(({ id }) => app.get?.[id]?.page ?? []);

  return h.div.class(PANEL).children(
    h.h2.class(PANEL_HEAD).children(`Free from ${from}`),
    (sizes.length > 0 || app.build !== null) &&
      h.div
        .class("grid grid-cols-2 gap-3")
        .children(
          sizes.length > 0 && bigNumber(h, "Its download", mb(sizes.reduce((sum, size) => sum + size, 0))),
          app.build !== null && bigNumber(h, "Building", shortMinutes(app.build.seconds)),
        ),
    h.p.class(PANEL_TEXT).children(
      "PISCO downloads ",
      fetched.flatMap(({ file, id }, at) => [at > 0 && " and ", h.span.key(id).class(num, small).children(file)]),
      ` from ${from}’s own site, checks it is the file we know, and builds ${app.title} on your computer. `,
      app.build === null ? "It is built once." : `It takes ${aboutMinutes(app.build.seconds)}, once.`,
    ),
    h.a
      .class(button("power", "lg"), "w-full")
      .attr("href", StoreRoute.Get.href({ search: { app: app.name } }))
      .children(`Get ${app.title} with PISCO`),
    app.install !== null && CommandLine(h, app.install),
    TryInTab(h, app),
    pages.map((page) =>
      h.p
        .key(page)
        .class(PANEL_SMALL)
        .children("Its own page is ", h.a.attr("href", page).children(`at ${new URL(page).hostname}`), "."),
    ),
  );
};

// The Steam app that ships an input, by its number.
const steamApp = (input: Input) => input.steam?.app ?? null;

const YoursPanel = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const given = app.inputs.filter(({ how }) => how === "yours");
  const pageOf = ({ id }: Input) => app.get?.[id]?.page ?? null;

  // Steam can ship one copy in parts, each an input of its own (its data, and a program for each system): the copy is
  // named once, by its first part.
  const copies = given.filter(
    (input, at) => steamApp(input) === null || given.findIndex((other) => steamApp(other) === steamApp(input)) === at,
  );

  return h.div.class(PANEL).children(
    h.h2.class(PANEL_HEAD).children("Needs your copy"),
    h.p.class(PANEL_TEXT).children(
      `We cannot give you ${app.title}. If you have `,
      copies.flatMap((input, at) => [at > 0 && " and ", ...fileName(h, input)]),
      `, PISCO checks it on your computer and builds ${app.type === "game" ? "the game" : "it"} there.`,
    ),
    // A folder has no fingerprint to check.
    given.some(({ kind, sha256 }) => kind === "file" && sha256 !== null) &&
      h.a.class(button("primary"), "w-full").attr("href", StoreRoute.Check.href()).children("Check your file"),
    TryInTab(h, app),
    app.install !== null && CommandLine(h, app.install),
    given.flatMap((input, at) => {
      const get = app.get?.[input.id];
      const page = pageOf(input);
      const steam = steamApp(input);

      return [
        get !== undefined &&
          h.p
            .key(input.id)
            .class(PANEL_SMALL)
            .children(
              sentence(get.how),
              page !== null &&
                given.findIndex((other) => pageOf(other) === page) === at && [
                  " ",
                  h.a.attr("href", page).children(`See ${new URL(page).hostname}`),
                ],
            ),
        // steam:// opens the person's Steam, which installs the app; PISCO then reads it where Steam put it. After the
        // last of a copy's parts.
        steam !== null &&
          given.findLastIndex((other) => steamApp(other) === steam) === at &&
          h.p
            .key(`${input.id}: steam`)
            .class(PANEL_SMALL)
            .children(
              "In your Steam library, PISCO finds it by itself: no folder to point it to. ",
              h.a.attr("href", `steam://install/${steam}`).children("Install it in Steam"),
            ),
      ];
    }),
    GetPisco(h, app),
  );
};

const LaterPanel = <M>(h: Html.H<M>) =>
  h.div
    .class(PANEL)
    .children(
      h.h2.class(PANEL_HEAD).children(KINDS.later.long),
      h.p
        .class(PANEL_TEXT)
        .children(
          "It runs, but only from PISCO’s source code for now. It will be here when it can be built or published like the others.",
        ),
    );

const panels = {
  here: HerePanel,
  free: FreePanel,
  yours: YoursPanel,
  later: LaterPanel,
};

const Safety = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const kind = kindOf(app);

  // Some apps that only a checkout builds may be given a network (a recipe's permissions.network), and the catalogue
  // does not say which: nothing is promised of them.
  if (kind === "later") {
    return null;
  }

  const lines = [
    "No network: it cannot reach the internet.",
    "No files of yours, but the ones you give it.",
    app.saves ?? "It keeps nothing after it ends.",
    ...(kind === "free" || kind === "yours"
      ? ["The file it is built from is checked on your computer and never sent anywhere."]
      : []),
  ];

  return h.div.class(PANEL).children(
    h.h2.class(PANEL_HEAD).children("What it can do"),
    h.ul
      .class("grid gap-[0.45rem] text-sm/[1.55]")
      .attr("role", "list")
      .children(
        lines.map((line) =>
          h.li
            .key(line)
            .class(
              "grid grid-cols-[1rem_1fr] gap-2 text-ink-2 [&>svg]:mt-[0.2rem] [&>svg]:size-4 [&>svg]:text-level-plays",
            )
            .children(CheckIcon(h), h.span(line)),
        ),
      ),
  );
};

const fact = <M>(h: Html.H<M>, name: string, ...value: View.Children<M, never>) => [
  h.dt.key(name).class("border-t border-rule py-[0.6rem] pr-4 text-muted").children(name),
  h.dd
    .key(`${name}: value`)
    .class("min-w-0 border-t border-rule py-[0.6rem] text-ink wrap-anywhere")
    .children(...value),
];

const Facts = <M>(h: Html.H<M>, app: CatalogueApp) =>
  h.section.class(SIDE_SECTION).children(
    h.h2.class(SECTION_HEAD).children("Facts"),
    h.dl.class(FACTS).children(
      fact(h, "Made for", systemOf(app).long),
      app.year !== null && fact(h, "Year", `${app.year}`),
      app.version !== null && fact(h, "Version", app.version),
      app.download !== null && fact(h, "Download", `${mb(app.download.bytes)} in ${app.download.files} files`),
      app.inputs
        .filter(({ how }) => how !== "built")
        .flatMap((input) => fact(h, `Its ${input.id}`, ...fileName(h, input))),
      fact(
        h,
        "Needs",
        app.needs_gpu ? "A browser with WebGPU: Chrome or Edge, or Safari on macOS 26" : "Any recent browser",
      ),
    ),
  );

const Curious = <M>(h: Html.H<M>, app: CatalogueApp) =>
  h.section.class(SIDE_SECTION).children(
    h.details.class("group").children(
      h.summary.class("cursor-pointer font-medium group-open:mb-3").children("How it works, for the curious"),
      h.dl.class(FACTS).children(
        fact(h, "Recipe", h.span.class(num, small).children(`recipes/${app.name}`)),
        fact(h, "Runtime", h.span.class(num, small).children(app.base)),
        app.inputs
          .filter(({ how }) => how !== "built")
          .flatMap(({ id, sha256 }) =>
            sha256 === null ? [] : fact(h, `sha256, ${id}`, h.span.class(num, small).children(sha256.join(", or "))),
          ),
        app.image !== null && fact(h, "Image", h.span.class(num, small).children(app.image)),
        fact(
          h,
          "How",
          "Its machine code is translated to C once, compiled to WebAssembly, and linked with a runtime that answers what it asks of its system.",
        ),
      ),
    ),
  );

const Checked = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const level = app.checked?.level ?? null;

  if (app.checked === null || level === null) {
    return h.section
      .class(SECTION)
      .children(
        h.h2.class(SECTION_HEAD).children("How far it is checked"),
        h.p.class(prose).children("Nobody has checked it yet."),
      );
  }

  return h.section.class(SECTION).children(
    h.h2.class(SECTION_HEAD).children("How far it is checked"),
    // In the flow of the text, so the meter sits on a line as it would in a sentence
    h.div
      .class("[&>*+*]:mt-4")
      .children(
        LevelMeter(h, app, "large"),
        h.p
          .class(prose)
          .children(
            app.checked.note !== null && `${sentence(app.checked.note)} `,
            `Checked against: ${sentence(app.checked.oracle)}`,
          ),
        h.p
          .class(small, muted, prose)
          .children(
            `${LEVELS[level].what} Every app is checked against the real system, or the closest thing to it we can run: Windows apps against Wine, Linux programs against Linux, consoles and Ataris against their emulators.`,
          ),
      ),
  );
};

// Short keys are drawn as keys; a phrase ("Ctrl, or the left mouse button") stays a phrase.
const keys = <M>(h: Html.H<M>, text: string) =>
  text.length > 6 || text.split(/, | /).length > 2 ? text : text.split(" ").map((key) => h.kbd.key(key).children(key));

const Controls = <M>(h: Html.H<M>, app: CatalogueApp) =>
  app.controls.length > 0 &&
  h.section.class(SECTION).children(
    h.h2.class(SECTION_HEAD).children("Controls"),
    // A control can be a sentence ("Ctrl, or the left mouse button"): on a phone the columns share the width
    h.div
      .class(
        "grid grid-cols-[max-content_1fr] items-baseline gap-x-4 gap-y-2 text-sm/[1.55] max-[36rem]:grid-cols-[minmax(0,2fr)_minmax(0,3fr)] [&_kbd]:text-[0.8rem]",
      )
      .children(
        app.controls.flatMap((control) => [
          h.span.key(control.keys).children(keys(h, control.keys)),
          h.span.key(`${control.keys}: does`).children(control.does),
        ]),
      ),
  );

const LICENCE_CELL = "border-t border-rule py-[0.55rem] align-top";

const Origin = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const parts = app.parts ?? [];
  const recipe = h.a.attr("href", `${repository}/tree/main/recipes/${app.name}`).children("How PISCO builds it");

  return h.section
    .class(SECTION)
    .children(
      h.h2.class(SECTION_HEAD).children("Where it comes from"),
      parts.length > 0 &&
        h.table
          .class("w-full border-collapse text-sm/[1.55]")
          .children(
            h.tbody(
              parts.map(({ home, id, licence, title }) =>
                h.tr
                  .key(id)
                  .children(
                    h.td.class(LICENCE_CELL).children(h.a.attr("href", home).children(title)),
                    h.td.class(LICENCE_CELL, "text-right font-mono text-xs/[1.55] text-muted").children(licence),
                  ),
              ),
            ),
          ),
      h.p
        .class(small, parts.length > 0 && "mt-3")
        .children(
          recipe,
          app.inputs.every(({ how }) => how === "built")
            ? "."
            : ". Nothing of it is in PISCO’s repository: only the steps, and the fingerprint of the file they expect.",
        ),
    );
};

const History = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const { build, checked, measured } = app;

  const events = [
    ...(checked !== null && checked.date !== null && checked.level !== null
      ? [{ date: checked.date, what: `Checked: ${LEVELS[checked.level].label.toLowerCase()}.` }]
      : []),
    ...(build === null
      ? []
      : [{ date: build.date, what: `Built in ${aboutMinutes(build.seconds)}, on ${build.machine}.` }]),
    ...(measured === null ? [] : [{ date: measured.date, what: "Published, and measured." }]),
  ].toSorted((a, b) => b.date.localeCompare(a.date));

  return (
    events.length > 0 &&
    h.section.class(SECTION).children(
      h.h2.class(SECTION_HEAD).children("History"),
      h.ul
        .class("grid text-sm/[1.55]")
        .attr("role", "list")
        .children(
          events.map(({ date, what }) =>
            h.li
              .key(what)
              .class("grid grid-cols-[6.5rem_1fr] gap-3 border-t border-rule py-[0.55rem]")
              .children(h.span.class(num, small).children(date), h.span(what)),
          ),
        ),
    )
  );
};

const Page = <M>(h: Html.H<M>, app: CatalogueApp) =>
  h.div(
    h.nav
      .class("flex gap-[0.5em] pt-6 pb-3 text-sm/[1.55] text-muted")
      .attr("aria-label", "Breadcrumb")
      .children(
        h.a.attr("href", StoreRoute.Apps.href()).children("Apps"),
        h.span.attr("aria-hidden", "true").children("/"),
        h.a.attr("href", StoreRoute.Apps.href({ search: { system: systemOf(app).id } })).children(systemOf(app).label),
      ),
    h.header
      .class("grid gap-3 pb-6")
      .children(
        h.h1
          .class(
            "font-serif text-[clamp(2rem,1.3rem+2.6vw,3.2rem)] leading-[1.04] font-semibold tracking-[-0.022em] text-balance",
          )
          .children(
            app.title,
            app.subtitle !== null && [
              " ",
              h.small
                .class(
                  "mt-[0.35em] block font-sans text-[0.42em] leading-[1.3] font-normal tracking-[-0.005em] text-muted",
                )
                .children(app.subtitle),
            ],
          ),
        h.div
          .class("flex flex-wrap items-center gap-x-4 gap-y-2")
          .children(
            KindBadge(h, app),
            SystemDot(h, app),
            app.year !== null && h.span.class(small, num).children(`${app.year}`),
            h.span.class(small, muted).children(app.maker),
            LevelMeter(h, app, "large"),
          ),
      ),
    h.div
      .class("grid grid-cols-[minmax(0,1fr)_21rem] items-start gap-8 max-[60rem]:grid-cols-[minmax(0,1fr)]")
      .children(
        h.div(
          Stage(h, app),
          h.div
            .class("mt-8")
            .children(
              h.section
                .class(SECTION)
                .children(
                  h.h2.class(SECTION_HEAD).children("About"),
                  h.div.class(prose).children(app.about.map((paragraph) => h.p.key(paragraph).children(paragraph))),
                ),
              Checked(h, app),
              Controls(h, app),
              Origin(h, app),
              History(h, app),
            ),
        ),
        h.aside
          .class("grid gap-4")
          .attr("aria-label", `Getting ${app.title}`)
          .children(
            app.type === "game" &&
              PlayOnComputer(h, { key: "play-on-computer", props: { name: app.name, title: app.title } }),
            panels[kindOf(app)](h, app),
            Safety(h, app),
            Facts(h, app),
            Curious(h, app),
          ),
      ),
  );

export const AppPageNoDeps = Html.component({
  name: "AppPage",
  props: Schema.Struct({ name: Schema.String }),
  model: Schema.Struct({}),
  message: Schema.Never,
  queries: { app: { query: ReadApp, args: ({ props }) => ({ name: props.name }) } },
}).make({
  init: () => ({}),
  update: ($) => $,
  head: ({ queries }) => {
    const app = lastRead(queries.app);

    return AsyncResult.isSuccess(app)
      ? [Head.title(`${app.value.title} · PISCO`), HtmlHead.meta({ name: "description", content: app.value.blurb })]
      : [];
  },
  view: (h) =>
    AsyncResult.matchWithError(lastRead(h.queries.app), {
      onInitial: () => h.p.class("py-12 text-center text-muted").children("Reading the catalogue…"),
      onError: (error) =>
        Match.value(error).pipe(
          Match.tag("NoSuchApp", () => NotFound(h)),
          Match.tag("CatalogueUnreadable", () => Unreadable(h)),
          Match.exhaustive,
        ),
      onDefect: () => Unreadable(h),
      onSuccess: ({ value }) => Page(h, value),
    }),
});

export const AppPage = AppPageNoDeps.pipe(Component.provide(ReadApp.layer));
