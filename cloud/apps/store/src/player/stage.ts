// SPDX-License-Identifier: GPL-2.0-or-later
// The stage, where a program runs (the home page and an app's page), as Tailwind classes: its frame, its screen, the
// bar under it and the light in that bar. Always dark, as a screen is. The Player draws the screen and the bar; the
// page around it draws the frame.
import type { Html } from "effect/ui/html";

// The frame, the page's. A container, so the bar's buttons lose their words when it is narrow.
export const stage = "@container relative overflow-hidden rounded-lg bg-stage text-stage-ink shadow-2";

// The screen: its layers in one grid cell, over each other. In full screen it is the whole screen.
export const stageScreen =
  "group/screen relative grid aspect-[16/10] place-items-center *:[grid-area:1/1] [&:fullscreen]:aspect-auto [&:fullscreen]:h-screen [&:fullscreen]:w-screen [&:fullscreen]:bg-black";

// The bar under the screen. Its buttons are small and quiet on the dark; on a narrow stage they keep only their icons,
// but for one that is words only (data-words). The machine's name is in the bar's colour, not the page's ink.
export const stageBar =
  "[&_[data-system]]:text-inherit flex min-h-11 flex-wrap items-center gap-3 border-t border-white/8 px-3 py-2 text-xs/[1.55] tracking-normal text-stage-muted [&_button]:min-h-8 [&_button]:border-white/16 [&_button]:bg-transparent [&_button]:px-[0.7rem] [&_button]:text-xs [&_button]:text-stage-ink [&_button:hover]:border-white/16 @max-[46rem]:[&_button_span]:hidden @max-[46rem]:[&_button:not([data-words])]:w-8 @max-[46rem]:[&_button:not([data-words])]:px-0";

export const stageStatus = "inline-flex items-center gap-[0.5em] text-stage-ink";

const LIGHT =
  "size-2 flex-none rounded-full bg-[#5d5a54] data-on:bg-power data-on:shadow-[0_0_6px_color-mix(in_oklab,var(--color-power)_70%,transparent)] data-ok:bg-[#4fae74] data-bad:bg-[#ef6a5a]";

// The power light: off, on (running or starting), ok (ended well) or bad.
export const Light = <M>(h: Html.H<M>, light: "off" | "on" | "ok" | "bad") =>
  h.span
    .class(LIGHT)
    .attr("data-on", light === "on" ? "" : undefined)
    .attr("data-ok", light === "ok" ? "" : undefined)
    .attr("data-bad", light === "bad" ? "" : undefined);
