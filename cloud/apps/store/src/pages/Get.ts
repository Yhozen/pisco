// SPDX-License-Identifier: GPL-2.0-or-later
// "PISCO on your computer", after docs/design/store/get.html: what a person can install today. Every line for a terminal
// is one the release it installs understands.
import { Effect, Schema } from "effect";
import { AsyncResult } from "effect/reactivity";
import type { View } from "effect/ui";
import { Component, Mount, UiSchema } from "effect/ui";
import { Html } from "effect/ui/html";
import { Tabs } from "effect/ui/kit";
import type { CatalogueApp } from "../catalogue/app.ts";
import { lastRead, ReadApps } from "../catalogue/Catalogue.ts";
import { aboutMinutes, kindOf, mb } from "../catalogue/words.ts";
import { CommandLine } from "../components/CopyButton.ts";
import { ShieldIcon } from "../components/icons.ts";
import { Poster } from "../components/Poster.ts";
import { LocalPisco } from "../local/LocalPisco.ts";
import { installLine, opens, Release, startLine } from "../release/release.ts";
import { StoreRoute } from "../routes.ts";

const System = Schema.Literals(["mac", "linux", "windows"]);

type System = typeof System.Type;

const isSystem = Schema.is(System);

const systemNames: Record<System, string> = { mac: "Mac", linux: "Linux", windows: "Windows" };

const shellFiles = { mac: "~/.zshrc", linux: "~/.bashrc, in most" };

export const systemOfPlatform = (platform: string): System => {
  if (/^win/i.test(platform)) {
    return "windows";
  }

  return /linux/i.test(platform) ? "linux" : "mac";
};

export const ReadSystem = Mount.make("ReadSystem", {}, (_: HTMLElement) =>
  Effect.sync(() => systemOfPlatform(navigator.platform)),
);

export const GetPageMessage = UiSchema.TaggedEnum({
  ReadSystem: { system: System },
  SelectedSystem: { system: System },
});

const pathLine = 'export PATH="$HOME/.pisco/bin:$PATH"';

const Banner = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const { build, publisher, maker, title } = app;
  const time = build === null ? "" : `: ${aboutMinutes(build.seconds)}`;

  const then = {
    here: `${title} comes ready from us.`,
    free: `${title} is downloaded from ${publisher ?? maker} and built here${time}, once.`,
    yours: `${title} is built here from your file${time}, once.`,
    later: "",
  }[kindOf(app)];

  return h.div
    .class("banner")
    .children(
      Poster(h, app),
      h.p(h.b(`To get ${title}, install PISCO first.`), " ", h.span.class("t-small", "muted").children(`Then ${then}`)),
    );
};

export const GetPageNoDeps = Html.component({
  name: "GetPage",
  // `app`: the one the person came for, by its name in the address.
  props: Schema.Struct({ app: Schema.optional(Schema.String), release: Schema.NullOr(Release) }),
  model: Schema.Struct({ system: Schema.NullOr(System) }),
  message: GetPageMessage,
  queries: { apps: { query: ReadApps, args: () => ({}) } },
}).make({
  init: () => ({ system: null }),
  update: {
    // What a person chose stays.
    ReadSystem: ($, { system }) => ($.model.system === null ? $.evolve({ system }) : $),
    SelectedSystem: ($, { system }) => $.evolve({ system }),
  },
  view: (h, model) => {
    const { release } = h.props;
    const system = model.system ?? "mac";
    const apps = AsyncResult.getOrElse(lastRead(h.queries.apps), () => []);
    const wanted = apps.find(({ install, name }) => name === h.props.app && install !== null);

    const step = (title: string, ...children: View.Children<typeof GetPageMessage.Type, never>) =>
      h.li.key(title).children(h.div(h.h3(title), ...children));

    const appSteps = (app: CatalogueApp) => {
      const start = startLine(release, app);

      return [
        step(
          `Get ${app.title}`,
          app.install !== null && CommandLine(h, app.install),
          h.p(
            {
              here: "It is fetched from us and checked.",
              free: `It asks before it downloads from ${app.publisher ?? app.maker}. The compiler is fetched too, the first time.`,
              yours:
                "Write where your file is in place of the part in < >. The compiler is fetched too, the first time.",
              later: "",
            }[kindOf(app)],
          ),
        ),
        start === null
          ? step(
              "Play it: not with this release",
              h.p(
                `PISCO ${release?.version ?? ""} builds ${app.title} and cannot show it on the screen. The next release can.`,
              ),
            )
          : step(
              app.type === "game" ? "Play it" : "Run it",
              CommandLine(h, start),
              h.p(
                opens(release)
                  ? "It opens in your browser, from your computer, without the internet."
                  : "It prints in the terminal. This needs Node 24.",
              ),
            ),
      ];
    };

    const steps = (on: "mac" | "linux") =>
      h.ol
        .class("get__steps")
        .attr("role", "list")
        .children(
          release === null
            ? step(
                "Install it",
                h.p(
                  "The line to install it is in ",
                  h.a
                    .attr("href", "https://github.com/Yhozen/pisco/blob/main/docs/images.md#installing-pisco")
                    .children("PISCO’s documentation"),
                  ".",
                ),
              )
            : step(
                "In a terminal",
                CommandLine(h, installLine(release)),
                h.p(
                  `It downloads PISCO ${release.version} for ${on === "mac" ? "Apple silicon or Intel" : "x86-64 or arm64"} (${mb(release.bytes[on])}), checks it against the release’s list of fingerprints, and puts it in ~/.pisco.`,
                ),
              ),
          step(
            "Let the terminal find it",
            CommandLine(h, pathLine),
            h.p(
              `It lasts until you close the terminal. To keep it, add the line to your shell’s file (${shellFiles[on]}).`,
            ),
          ),
          wanted === undefined
            ? step(
                "See what it can get",
                CommandLine(h, "pisco search"),
                h.p(
                  "Or pick one in ",
                  h.a.attr("href", StoreRoute.Apps.href()).children("Apps"),
                  ": its page has its line.",
                ),
              )
            : appSteps(wanted),
        );

    return h.div.children(
      wanted !== undefined && Banner(h, wanted),
      h.div.class("get").children(
        h.div.class("get__main").children(
          h.header
            .class("stack")
            .children(
              h.h1.class("t-title").children("PISCO on your computer"),
              h.p
                .class("t-lede")
                .children(
                  "For a game you own, or one its maker gives away, PISCO builds it on your computer, once. Then it runs without the internet.",
                ),
            ),
          Tabs(h, {
            key: "system",
            props: { value: system, tabs: System.literals.map((value) => ({ value })) },
            onEmit: {
              Selected: ({ value }) => GetPageMessage.SelectedSystem({ system: isSystem(value) ? value : system }),
            },
            view: (tabs) =>
              tabs
                .root(h.div)
                .class("get__main")
                .onMount(ReadSystem().pipe(Mount.map((read) => GetPageMessage.ReadSystem({ system: read }))))
                .children(
                  tabs
                    .list(h.div)
                    .class("toggle-group")
                    .attr("aria-label", "Your computer")
                    .children(
                      System.literals.map((value) =>
                        tabs
                          .tab({ element: h.button, value })
                          .key(value)
                          .attr("data-pressed", value === system ? "" : undefined)
                          .children(systemNames[value]),
                      ),
                    ),
                  tabs
                    .panel({ element: h.div, value: system })
                    ?.key(system)
                    .children(
                      system === "windows"
                        ? h.ol
                            .class("get__steps")
                            .attr("role", "list")
                            .children(
                              step(
                                "Not yet",
                                h.p(
                                  "PISCO itself runs on Mac and Linux for now. On Windows, the apps that run from a link work in Chrome or Edge.",
                                ),
                              ),
                            )
                        : steps(system),
                    ),
                ),
          }),
        ),
        h.aside
          .class("get__side")
          .attr("aria-label", "Good to know")
          .children(
            LocalPisco(h, { key: "local", props: { offer: opens(release) } }),
            h.div
              .class("promise")
              .children(
                ShieldIcon(h),
                h.div(
                  h.b("One folder."),
                  " PISCO keeps everything in ",
                  h.span.class("mono", "t-small").children("~/.pisco"),
                  ": itself, the apps, the compiler. Removing that folder removes it all. It changes nothing else on your computer.",
                ),
              ),
            h.section(
              h.h2.class("t-label").children("What it needs"),
              h.dl
                .class("facts")
                .children(
                  h.dt("To build an app"),
                  h.dd("Python 3, bash, curl and tar"),
                  h.dt("To run a program in the terminal"),
                  h.dd("Node 24"),
                  opens(release) && [
                    h.dt.key("see").children("To see and play an app"),
                    h.dd.key("see: value").children("A browser with WebGPU: Chrome or Edge, or Safari on macOS 26"),
                  ],
                ),
            ),
          ),
      ),
    );
  },
});

export const GetPage = GetPageNoDeps.pipe(Component.provide(ReadApps.layer));
