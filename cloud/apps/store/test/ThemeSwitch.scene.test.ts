// SPDX-License-Identifier: GPL-2.0-or-later
import { describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { ReadTheme, SwitchTheme, ThemeSwitchMessage, ThemeSwitchNoDeps } from "../src/components/ThemeSwitch.ts";

const button = (name: string) => HtmlLocator.role("button", { name });

describe("ThemeSwitch", () => {
  it.effect("reads the page's theme once mounted, then offers the other", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(ThemeSwitchNoDeps, {});
      s.expect(button("Switch the theme"))
        .toExist()
        .expectMount(ReadTheme())
        .mounted(ReadTheme, "light")
        .expect(button("Use the dark theme"))
        .toExist()
        .click(button("Use the dark theme"))
        .expectExact(SwitchTheme.make({ theme: "dark" }))
        .resolve(SwitchTheme, ThemeSwitchMessage.SucceededSwitchTheme({ theme: "dark" }))
        .expect(button("Use the light theme"))
        .toExist();
    }),
  );

  it.effect("a click before the theme is known switches nothing", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(ThemeSwitchNoDeps, {});
      s.expectMount(ReadTheme()).click(button("Switch the theme")).expect(button("Switch the theme")).toExist();
    }),
  );
});
