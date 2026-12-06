// SPDX-License-Identifier: GPL-2.0-or-later
// KindBadge, LevelMeter and the machine's name: the marks a card and an app's page share.
import type { Html } from "effect/ui/html";
import type { CatalogueApp, Level } from "../catalogue/app.ts";
import type { Kind, System } from "../catalogue/words.ts";
import { KINDS, kindOf, LEVELS, systemOf } from "../catalogue/words.ts";

export const KindMark = <M>(h: Html.H<M>, kind: Kind) =>
  h.span.class("kind").attrs({ "data-kind": kind, title: KINDS[kind].what }).children(KINDS[kind].label);

export const KindBadge = <M>(h: Html.H<M>, app: CatalogueApp) => KindMark(h, kindOf(app));

export const SystemMark = <M>(h: Html.H<M>, system: System) =>
  h.span.class("system").attr("data-system", system.id).children(system.label);

export const SystemDot = <M>(h: Html.H<M>, app: CatalogueApp) => SystemMark(h, systemOf(app));

// How far an app is checked, as three bars.
export const LevelMark = <M>(h: Html.H<M>, level: Level, size: "small" | "large") => {
  const { label, rank, what } = LEVELS[level];

  return h.span
    .class("level", size === "large" && "level--lg")
    .attrs({
      "data-level": level,
      role: "meter",
      "aria-valuemin": "0",
      "aria-valuemax": "3",
      "aria-valuenow": `${rank}`,
      "aria-label": `Checked: ${label}`,
      title: what,
    })
    .children(h.span.class("level__track").attr("aria-hidden", "true").children(h.i(), h.i(), h.i()), label);
};

// An app nobody has checked has no meter.
export const LevelMeter = <M>(h: Html.H<M>, app: CatalogueApp, size: "small" | "large") => {
  const level = app.checked?.level ?? null;

  return level === null ? null : LevelMark(h, level, size);
};
