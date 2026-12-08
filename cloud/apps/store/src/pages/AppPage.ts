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
import { PlayOnComputer } from "../local/PlayOnComputer.ts";
import { Player } from "../player/Player.ts";
import { release } from "../release/current.ts";
import { startLine } from "../release/release.ts";
import { StoreRoute } from "../routes.ts";
import { NotFound, Unreadable } from "./NotHere.ts";

const repository = "https://github.com/Yhozen/pisco";

// What the bar under the picture says of an app that does not start here.
const barWords: Record<Exclude<Kind, "here">, string> = {
  free: "Built on your computer, once",
  yours: "Built from your copy, on your computer",
  later: KINDS.later.what,
};

const Stage = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const kind = kindOf(app);

  return h.section
    .class("stage")
    .attr("aria-label", app.title)
    .children(
      app.play === null
        ? [
            h.div.key("screen").class("stage__screen").children(Poster(h, app)),
            h.div
              .key("bar")
              .class("stage__bar")
              .children(
                h.span
                  .class("stage__status")
                  .children(h.span.class("light"), kind === "here" ? app.title : barWords[kind]),
                kind === "here" && SystemDot(h, app),
              ),
          ]
        : Player(h, { key: "player", props: { app, play: app.play } }),
    );
};

const bigNumber = <M>(h: Html.H<M>, label: string, value: string) =>
  h.div.key(label).children(h.span.class("t-label").children(label), h.span.class("big-num").children(value));

const fileName = <M>(h: Html.H<M>, { file, size }: Input) => [
  h.span.class("mono", "t-small").children(file),
  size !== null && ` (${mb(size)})`,
];

const GetPisco = <M>(h: Html.H<M>, app: CatalogueApp) =>
  h.a
    .class("t-small")
    .attr("href", StoreRoute.Get.href({ search: { app: app.name } }))
    .children("Get PISCO: one line in a terminal");

const HerePanel = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const { download, measured } = app;
  const first = measured?.first_seconds ?? null;
  const start = startLine(release, app);

  return [
    h.div
      .key("here")
      .class("panel")
      .children(
        h.h2(`${verbOf(app)} it here`),
        h.p(
          app.play === null
            ? "It is not on this site yet. With PISCO installed, it runs on your computer."
            : "It runs in this browser. Nothing is fetched before you start it.",
        ),
        (download !== null || first !== null) &&
          h.div
            .class("split")
            .children(
              download !== null && bigNumber(h, "Download", mb(download.bytes)),
              first !== null && bigNumber(h, app.needs_gpu ? "First picture" : "First line", `${first.toFixed(1)} s`),
            ),
        measured !== null &&
          first !== null &&
          h.p
            .class("t-small", "muted")
            .children(
              `Measured on ${measured.date} with ${measured.host}: ${measured.machine.cpu}, ${measured.machine.cores} cores, ${measured.machine.os}.`,
            ),
        download !== null &&
          h.p.class("t-small", "muted").children(`Sent compressed, the download is ${mb(download.gzip)}.`),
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
      .class("panel")
      .children(
        h.h2("On your computer"),
        h.p("With PISCO installed, it runs without this site, and keeps its saves in a folder of yours."),
        app.install !== null && CommandLine(h, app.install),
        start !== null && CommandLine(h, start),
        GetPisco(h, app),
      ),
  ];
};

const FreePanel = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const from = app.publisher ?? app.maker;
  const fetched = app.inputs.filter(({ how }) => how === "publisher");
  const sizes = fetched.flatMap(({ size }) => (size === null ? [] : [size]));
  const pages = fetched.flatMap(({ id }) => app.get?.[id]?.page ?? []);

  return h.div.class("panel").children(
    h.h2(`Free from ${from}`),
    (sizes.length > 0 || app.build !== null) &&
      h.div
        .class("split")
        .children(
          sizes.length > 0 && bigNumber(h, "Its download", mb(sizes.reduce((sum, size) => sum + size, 0))),
          app.build !== null && bigNumber(h, "Building", shortMinutes(app.build.seconds)),
        ),
    h.p(
      "PISCO downloads ",
      fetched.flatMap(({ file, id }, at) => [
        at > 0 && " and ",
        h.span.key(id).class("mono", "t-small").children(file),
      ]),
      ` from ${from}’s own site, checks it is the file we know, and builds ${app.title} on your computer. `,
      app.build === null ? "It is built once." : `It takes ${aboutMinutes(app.build.seconds)}, once.`,
    ),
    h.a
      .class("button", "button--power", "button--lg")
      .attr("href", StoreRoute.Get.href({ search: { app: app.name } }))
      .children(`Get ${app.title} with PISCO`),
    app.install !== null && CommandLine(h, app.install),
    pages.map((page) =>
      h.p
        .key(page)
        .class("t-small", "muted")
        .children("Its own page is ", h.a.attr("href", page).children(`at ${new URL(page).hostname}`), "."),
    ),
  );
};

const YoursPanel = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const given = app.inputs.filter(({ how }) => how === "yours");

  return h.div.class("panel").children(
    h.h2("Needs your copy"),
    h.p(
      `We cannot give you ${app.title}. If you have `,
      given.flatMap((input, at) => [at > 0 && " and ", ...fileName(h, input)]),
      `, PISCO checks it on your computer and builds ${app.type === "game" ? "the game" : "it"} there.`,
    ),
    // A folder has no fingerprint to check.
    given.some(({ kind, sha256 }) => kind === "file" && sha256 !== null) &&
      h.a.class("button", "button--primary").attr("href", StoreRoute.Check.href()).children("Check your file"),
    app.install !== null && CommandLine(h, app.install),
    given.flatMap((input) => {
      const get = app.get?.[input.id];
      const steam = input.steam ?? null;

      return [
        get !== undefined &&
          h.p
            .key(input.id)
            .class("t-small", "muted")
            .children(
              sentence(get.how),
              get.page !== null && [" ", h.a.attr("href", get.page).children(`See ${new URL(get.page).hostname}`)],
            ),
        // steam:// opens the person's Steam, which installs the app; PISCO then reads it where Steam put it.
        steam !== null &&
          h.p
            .key(`${input.id}: steam`)
            .class("t-small")
            .children(
              "In your Steam library, PISCO finds it by itself: no folder to point it to. ",
              h.a.attr("href", `steam://install/${steam.app}`).children("Install it in Steam"),
            ),
      ];
    }),
    GetPisco(h, app),
  );
};

const LaterPanel = <M>(h: Html.H<M>) =>
  h.div
    .class("panel")
    .children(
      h.h2(KINDS.later.long),
      h.p(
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

  return h.div.class("panel").children(
    h.h2("What it can do"),
    h.ul
      .class("safety")
      .attr("role", "list")
      .children(lines.map((line) => h.li.key(line).children(CheckIcon(h), h.span(line)))),
  );
};

const fact = <M>(h: Html.H<M>, name: string, ...value: View.Children<M, never>) => [
  h.dt.key(name).children(name),
  h.dd.key(`${name}: value`).children(...value),
];

const Facts = <M>(h: Html.H<M>, app: CatalogueApp) =>
  h.section(
    h.h2("Facts"),
    h.dl.class("facts").children(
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
  h.section(
    h.details.class("collapsible").children(
      h.summary("How it works, for the curious"),
      h.dl.class("facts").children(
        fact(h, "Recipe", h.span.class("mono", "t-small").children(`recipes/${app.name}`)),
        fact(h, "Runtime", h.span.class("mono", "t-small").children(app.base)),
        app.inputs
          .filter(({ how }) => how !== "built")
          .flatMap(({ id, sha256 }) =>
            sha256 === null
              ? []
              : fact(h, `sha256, ${id}`, h.span.class("mono", "t-small").children(sha256.join(", or "))),
          ),
        app.image !== null && fact(h, "Image", h.span.class("mono", "t-small").children(app.image)),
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
    return h.section(h.h2("How far it is checked"), h.p.class("prose").children("Nobody has checked it yet."));
  }

  return h.section(
    h.h2("How far it is checked"),
    h.div
      .class("stack")
      .children(
        LevelMeter(h, app, "large"),
        h.p
          .class("prose")
          .children(
            app.checked.note !== null && `${sentence(app.checked.note)} `,
            `Checked against: ${sentence(app.checked.oracle)}`,
          ),
        h.p
          .class("t-small", "muted", "prose")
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
  h.section(
    h.h2("Controls"),
    h.div
      .class("controls")
      .children(
        app.controls.flatMap((control) => [
          h.span.key(control.keys).children(keys(h, control.keys)),
          h.span.key(`${control.keys}: does`).children(control.does),
        ]),
      ),
  );

const Origin = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const parts = app.parts ?? [];
  const recipe = h.a.attr("href", `${repository}/tree/main/recipes/${app.name}`).children("How PISCO builds it");

  return h.section(
    h.h2("Where it comes from"),
    parts.length > 0 &&
      h.table
        .class("licences")
        .children(
          h.tbody(
            parts.map(({ home, id, licence, title }) =>
              h.tr.key(id).children(h.td(h.a.attr("href", home).children(title)), h.td(licence)),
            ),
          ),
        ),
    h.p
      .class("t-small")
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
    h.section(
      h.h2("History"),
      h.ul
        .class("history")
        .attr("role", "list")
        .children(
          events.map(({ date, what }) =>
            h.li.key(what).children(h.span.class("num", "t-small").children(date), h.span(what)),
          ),
        ),
    )
  );
};

const Page = <M>(h: Html.H<M>, app: CatalogueApp) =>
  h.div(
    h.nav
      .class("crumbs")
      .attr("aria-label", "Breadcrumb")
      .children(
        h.a.attr("href", StoreRoute.Apps.href()).children("Apps"),
        h.span.attr("aria-hidden", "true").children("/"),
        h.a.attr("href", StoreRoute.Apps.href({ search: { system: systemOf(app).id } })).children(systemOf(app).label),
      ),
    h.header
      .class("app-head")
      .children(
        h.h1(app.title, app.subtitle !== null && [" ", h.small(app.subtitle)]),
        h.div
          .class("row")
          .children(
            KindBadge(h, app),
            SystemDot(h, app),
            app.year !== null && h.span.class("t-small", "num").children(`${app.year}`),
            h.span.class("t-small", "muted").children(app.maker),
            LevelMeter(h, app, "large"),
          ),
      ),
    h.div.class("app-main").children(
      h.div(
        Stage(h, app),
        h.div
          .class("details")
          .children(
            h.section(
              h.h2("About"),
              h.div.class("prose").children(app.about.map((paragraph) => h.p.key(paragraph).children(paragraph))),
            ),
            Checked(h, app),
            Controls(h, app),
            Origin(h, app),
            History(h, app),
          ),
      ),
      h.aside
        .class("side")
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
      onInitial: () => h.p.class("empty").children("Reading the catalogue…"),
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
