// SPDX-License-Identifier: GPL-2.0-or-later
// The moon button in the SiteBar. The page follows the system's theme until a person picks one; the choice is
// kept in localStorage ("pisco-theme") and applied before the first paint by index.html's inline script.
import { Effect, Schema } from "effect";
import { Command, Component, Mount, UiSchema } from "effect/ui";
import { Html } from "effect/ui/html";
import { MoonIcon, SunIcon } from "./icons.ts";

export const Theme = Schema.Literals(["light", "dark"]);

export type Theme = typeof Theme.Type;

// The server cannot know the theme a page will show, so the switch starts "unknown" and reads it once mounted.
const Shown = Schema.Literals(["unknown", "light", "dark"]);

const labels: Record<typeof Shown.Type, string> = {
  unknown: "Switch the theme",
  light: "Use the dark theme",
  dark: "Use the light theme",
};

export const ThemeSwitchMessage = UiSchema.TaggedEnum({
  ReadTheme: { theme: Theme },
  ClickedThemeSwitch: {},
  SucceededSwitchTheme: { theme: Theme },
});

const isTheme = Schema.is(Theme);

const themeOf = (root: HTMLElement): Theme => {
  const forced = root.dataset["theme"];

  if (isTheme(forced)) {
    return forced;
  }

  return matchMedia("(prefers-color-scheme: dark)").matches ? "dark" : "light";
};

export const ReadTheme = Mount.make("ReadTheme", {}, (node: HTMLElement) =>
  Effect.sync(() => themeOf(node.ownerDocument.documentElement)),
);

export class SwitchTheme extends Command.Service<SwitchTheme>()("store/SwitchTheme", {
  args: { theme: Theme },
  success: ThemeSwitchMessage,
}) {
  static readonly layer = this.toLayer(({ theme }) =>
    Effect.sync(() => {
      document.documentElement.dataset["theme"] = theme;
    }).pipe(
      // A browser that refuses storage (a private window) still switches; the choice is not kept.
      Effect.andThen(Effect.ignore(Effect.try(() => localStorage.setItem("pisco-theme", theme)))),
      Effect.as(ThemeSwitchMessage.SucceededSwitchTheme({ theme })),
    ),
  );
}

const other = (theme: Theme): Theme => (theme === "dark" ? "light" : "dark");

export const ThemeSwitchNoDeps = Html.component({
  name: "ThemeSwitch",
  // turned: switched by a click on this page, so the new icon turns in; the first one read does not
  model: Schema.Struct({ theme: Shown, turned: Schema.Boolean }),
  message: ThemeSwitchMessage,
}).make({
  init: () => ({ theme: "unknown" as const, turned: false }),
  update: {
    ReadTheme: ($, { theme }) => $.evolve({ theme }),
    ClickedThemeSwitch: ($) =>
      $.model.theme === "unknown" ? $ : $.run(SwitchTheme.make({ theme: other($.model.theme) })),
    SucceededSwitchTheme: ($, { theme }) => $.evolve({ theme, turned: true }),
  },
  view: (h, { theme, turned }) => {
    const icon = theme === "dark" ? SunIcon(h) : MoonIcon(h);

    return h.button
      .class(
        "grid size-9 cursor-pointer place-items-center rounded-sm border-0 bg-transparent text-muted transition-transform duration-(--t-press) ease-out active:scale-[0.94] [&_svg]:size-[1.1rem]",
      )
      .attr("type", "button")
      .attr("aria-label", labels[theme])
      .on("click", ThemeSwitchMessage.ClickedThemeSwitch())
      .onMount(ReadTheme().pipe(Mount.map((read) => ThemeSwitchMessage.ReadTheme({ theme: read }))))
      .children(turned ? h.span.key(theme).class("grid motion-safe:animate-turn-in").children(icon) : icon);
  },
});

export const ThemeSwitch = ThemeSwitchNoDeps.pipe(Component.provide(SwitchTheme.layer));
