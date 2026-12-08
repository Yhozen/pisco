// SPDX-License-Identifier: GPL-2.0-or-later
// KindBadge, LevelMeter and the machine's name: the marks a card and an app's page share.
import type { Html } from "effect/ui/html";
import type { CatalogueApp, Level } from "../catalogue/app.ts";
import type { Kind, System } from "../catalogue/words.ts";
import { KINDS, kindOf, LEVELS, systemOf } from "../catalogue/words.ts";

// A system's colour, as --dot (a cartridge label's colour, never a logo); one with none is muted.
const DOTS = new Map<string, string>([
  ["xbox", "[--dot:var(--color-sys-xbox)]"],
  ["win32", "[--dot:var(--color-sys-win32)]"],
  ["win64", "[--dot:var(--color-sys-win64)]"],
  ["linux", "[--dot:var(--color-sys-linux)]"],
  ["machine", "[--dot:var(--color-sys-machine)]"],
  ["dos", "[--dot:var(--color-sys-dos)]"],
  ["a2600", "[--dot:var(--color-sys-a2600)]"],
  ["a800", "[--dot:var(--color-sys-a800)]"],
  ["ps5", "[--dot:var(--color-sys-ps5)]"],
]);

export const dotOf = (id: string): string => DOTS.get(id) ?? "[--dot:var(--color-muted)]";

// Where the badge is: on the page, or over a picture (a card's corner), where it is dark and its colours lighter.
type Over = "page" | "picture";

const KIND_BASE =
  "inline-flex items-center gap-[0.4em] whitespace-nowrap rounded-full py-[0.35em] pr-[0.6em] pl-[0.5em] text-xs leading-none font-medium tracking-[0.01em] before:size-[0.6em] before:flex-none before:rounded-full";

const KIND_OVER: Record<Over, string> = {
  page: "text-(--k) bg-[color-mix(in_oklab,var(--k)_11%,transparent)]",
  picture: "bg-[rgba(10,10,10,0.72)] text-white backdrop-blur-[8px]",
};

// The dot's shape says the kind as well as its colour: full, half, empty, a square.
const KIND_DOT: Record<Kind, string> = {
  here: "before:bg-(--k)",
  free: "before:bg-[linear-gradient(90deg,var(--k)_50%,transparent_50%)] before:shadow-[inset_0_0_0_1.5px_var(--k)]",
  yours: "before:shadow-[inset_0_0_0_1.5px_var(--k)]",
  later: "before:rounded-[2px] before:shadow-[inset_0_0_0_1.5px_var(--k)]",
};

const KIND_COLOUR: Record<Over, Record<Kind, string>> = {
  page: {
    here: "[--k:var(--color-kind-here)]",
    free: "[--k:var(--color-kind-free)]",
    yours: "[--k:var(--color-kind-yours)]",
    later: "[--k:var(--color-muted)]",
  },
  picture: {
    here: "[--k:var(--color-power)]",
    free: "[--k:#8fbdf0]",
    yours: "[--k:#c3b6ea]",
    later: "[--k:#d8d4ca]",
  },
};

export const KindMark = <M>(h: Html.H<M>, kind: Kind, over: Over = "page") =>
  h.span
    .class(KIND_BASE, KIND_OVER[over], KIND_DOT[kind], KIND_COLOUR[over][kind])
    .attrs({ "data-kind": kind, title: KINDS[kind].what })
    .children(KINDS[kind].label);

export const KindBadge = <M>(h: Html.H<M>, app: CatalogueApp, over: Over = "page") => KindMark(h, kindOf(app), over);

export const SystemMark = <M>(h: Html.H<M>, system: System) =>
  h.span
    .class(
      "inline-flex items-center gap-[0.45em] whitespace-nowrap text-sm leading-[inherit] text-ink-2 before:size-[0.55em] before:flex-none before:rounded-full before:bg-(--dot)",
      dotOf(system.id),
    )
    .attr("data-system", system.id)
    .children(system.label);

export const SystemDot = <M>(h: Html.H<M>, app: CatalogueApp) => SystemMark(h, systemOf(app));

const LEVEL_COLOUR: Record<Level, string> = {
  plays: "[--lv:var(--color-level-plays)]",
  starts: "[--lv:var(--color-level-starts)]",
  builds: "[--lv:var(--color-level-builds)]",
};

const BAR_HEIGHTS = ["h-[40%]", "h-[70%]", "h-full"] as const;

// How far an app is checked, as three bars.
export const LevelMark = <M>(h: Html.H<M>, level: Level, size: "small" | "large") => {
  const { label, rank, what } = LEVELS[level];
  const large = size === "large";

  return h.span
    .class(
      "inline-flex items-center gap-[0.45em] whitespace-nowrap leading-none font-semibold tracking-[0.02em] text-(--lv)",
      large ? "text-sm" : "text-xs",
      LEVEL_COLOUR[level],
    )
    .attrs({
      "data-level": level,
      role: "meter",
      "aria-valuemin": "0",
      "aria-valuemax": "3",
      "aria-valuenow": `${rank}`,
      "aria-label": `Checked: ${label}`,
      title: what,
    })
    .children(
      h.span
        .class("inline-grid grid-flow-col items-end gap-[2px]", large ? "h-[1.1rem]" : "h-[0.8rem]")
        .attr("aria-hidden", "true")
        .children(
          BAR_HEIGHTS.map((height, i) =>
            h.i
              .key(`${i}`)
              .class("rounded-[1px]", large ? "w-[4px]" : "w-[3px]", height, i < rank ? "bg-(--lv)" : "bg-level-off"),
          ),
        ),
      label,
    );
};

// An app nobody has checked has no meter.
export const LevelMeter = <M>(h: Html.H<M>, app: CatalogueApp, size: "small" | "large") => {
  const level = app.checked?.level ?? null;

  return level === null ? null : LevelMark(h, level, size);
};
