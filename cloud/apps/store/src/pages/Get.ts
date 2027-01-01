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
import { installLine, installLineWindows, opens, Release, startLine } from "../release/release.ts";
import { StoreRoute } from "../routes.ts";
import { facts, label, promise, lede, muted, num, small, title, toggle, toggleGroup } from "../ui/style.ts";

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

const pathLineWindows = String.raw`$env:PATH = "$HOME\.pisco\bin;$env:PATH"`;

// An app that has to be built is built elsewhere, and its folder is installed on Windows.
const appsInWsl = String.raw`\\wsl.localhost\<distribution>\home\<you>\.pisco\apps`;

const fromWsl = (name: string): string => `pisco install ${appsInWsl}\\${name}`;

// The steps, numbered, each under a rule.
const STEPS = "[counter-reset:s]";

const STEP =
  "grid grid-cols-[2rem_minmax(0,1fr)] gap-3 border-t border-rule py-4 before:font-mono before:text-sm/[1.5] before:font-medium before:tracking-normal before:text-muted before:content-[counter(s)] before:[counter-increment:s]";

// A column of the page; what is in it may be narrower than its content (a long command scrolls).
const COLUMN = "grid min-w-0 gap-6 *:min-w-0";

// `builds`: whether PISCO builds on the person's computer. On Windows it does not.
const Banner = <M>(h: Html.H<M>, app: CatalogueApp, builds: boolean) => {
  const { build, publisher, maker, title } = app;
  const time = build === null ? "" : `: ${aboutMinutes(build.seconds)}`;

  const then = {
    here: `${title} comes ready from us.`,
    free: `${title} is downloaded from ${publisher ?? maker} and built here${time}, once.`,
    yours: `${title} is built here from your file${time}, once.`,
    later: "",
  }[kindOf(app)];

  const next = builds || kindOf(app) === "here" ? then : `${title} is built in WSL and brought to Windows.`;

  return h.div
    .class("mt-6 grid grid-cols-[5rem_1fr] items-center gap-4 rounded-lg border border-rule bg-surface p-4")
    .children(
      Poster(h, app, { corners: "sm" }),
      h.p(h.b(`To get ${title}, install PISCO first.`), " ", h.span.class(small, muted).children(`Then ${next}`)),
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

    const step = (head: string, ...children: View.Children<typeof GetPageMessage.Type, never>) =>
      h.li
        .key(head)
        .class(STEP)
        .children(
          h.div
            .class("grid min-w-0 gap-2 [&_p]:text-sm/[1.55] [&_p]:text-ink-2")
            .children(h.h3.class("text-md/[1.4] font-semibold").children(head), ...children),
        );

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
        .class(STEPS)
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
                CommandLine(h, installLine),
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

    // The Windows release plays apps and builds none (docs/images.md#installing-pisco).
    const builtInWsl = (app: CatalogueApp, install: string) => [
      step(
        `Build ${app.title} in WSL`,
        CommandLine(h, install),
        h.p(
          "On Windows PISCO plays apps and does not build them. Install PISCO in WSL as the Linux tab says, and run this line there. A Mac or another computer with Linux does too.",
        ),
      ),
      step(
        "Bring it to Windows",
        CommandLine(h, fromWsl(app.name)),
        h.p("In PowerShell. Write your distribution and your name there in place of the parts in < >."),
      ),
      step(
        app.type === "game" ? "Play it" : "Run it",
        CommandLine(h, `pisco open ${app.name}`),
        h.p(
          app.type === "game"
            ? "Or start it from PISCO Play, in the Start menu."
            : "It opens in your browser, from your computer.",
        ),
      ),
    ];

    const windowsApp = (app: CatalogueApp | undefined) => {
      if (app === undefined || app.install === null) {
        return step(
          "Open PISCO Play",
          h.p(
            "It is in the Start menu, with the games it can get by itself. A game you own is built in WSL, on Linux or on a Mac first: its page in ",
            h.a.attr("href", StoreRoute.Apps.href()).children("Apps"),
            " has the lines.",
          ),
        );
      }

      return kindOf(app) === "here" ? appSteps(app) : builtInWsl(app, app.install);
    };

    const windowsSteps = (from: Release, bytes: number) =>
      h.ol
        .class(STEPS)
        .attr("role", "list")
        .children(
          step(
            "In PowerShell",
            CommandLine(h, installLineWindows),
            h.p(
              `It downloads PISCO ${from.version} for x86-64 (${mb(bytes)}), checks it against the release’s list of fingerprints, puts it in .pisco in your own folder, and puts PISCO Play in the Start menu. Its programs are not signed, so Windows may ask before it starts them.`,
            ),
          ),
          step(
            "Let the terminal find it",
            CommandLine(h, pathLineWindows),
            h.p("It lasts until you close the terminal. PISCO Play does not need it."),
          ),
          windowsApp(wanted),
        );

    const notForWindows = () =>
      h.ol
        .class(STEPS)
        .attr("role", "list")
        .children(
          step(
            "Not yet",
            h.p(
              "PISCO itself runs on Mac and Linux for now. On Windows, the apps that run from a link work in Chrome or Edge.",
            ),
          ),
        );

    const windows = () => {
      const bytes = release?.bytes.windows ?? null;

      return release === null || bytes === null ? notForWindows() : windowsSteps(release, bytes);
    };

    return h.div.children(
      wanted !== undefined && Banner(h, wanted, system !== "windows"),
      h.div
        .class(
          "grid grid-cols-[minmax(0,1fr)_minmax(0,24rem)] items-start gap-12 pt-8 pb-6 max-[60rem]:grid-cols-[minmax(0,1fr)]",
        )
        .children(
          h.div.class(COLUMN).children(
            h.header
              .class("[&>*+*]:mt-4")
              .children(
                h.h1.class(title).children("PISCO on your computer"),
                h.p
                  .class(lede)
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
                  .class(COLUMN)
                  .onMount(ReadSystem().pipe(Mount.map((read) => GetPageMessage.ReadSystem({ system: read }))))
                  .children(
                    tabs
                      .list(h.div)
                      .class(toggleGroup)
                      .attr("aria-label", "Your computer")
                      .children(
                        System.literals.map((value) =>
                          tabs
                            .tab({ element: h.button, value })
                            .key(value)
                            .class(toggle)
                            .attr("data-pressed", value === system ? "" : undefined)
                            .children(systemNames[value]),
                        ),
                      ),
                    tabs
                      .panel({ element: h.div, value: system })
                      ?.key(system)
                      .children(system === "windows" ? windows() : steps(system)),
                  ),
            }),
          ),
          h.aside
            .class(COLUMN)
            .attr("aria-label", "Good to know")
            .children(
              LocalPisco(h, { key: "local", props: { offer: opens(release) } }),
              h.div
                .class(promise)
                .children(
                  ShieldIcon(h),
                  h.div(
                    h.b("One folder."),
                    " PISCO keeps everything in ",
                    h.span.class(num, small).children("~/.pisco"),
                    system === "windows"
                      ? ": itself and the apps. Beside it there is only PISCO Play’s shortcut in the Start menu. Removing both removes it all."
                      : ": itself, the apps, the compiler. Removing that folder removes it all. It changes nothing else on your computer.",
                  ),
                ),
              h.section(
                h.h2.class(label, "mb-3").children("What it needs"),
                h.dl
                  .class(facts)
                  .children(
                    h.dt("To build an app"),
                    h.dd("curl and tar, on Mac or Linux"),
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
