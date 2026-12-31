// SPDX-License-Identifier: GPL-2.0-or-later
// Small marks the launcher's pages share: where a game is (its group's dot and words), how far it is checked, its
// system, and a pad's buttons.
import type { Html } from "effect/ui/html";
import type { CatalogueApp } from "@pisco-cloud/store/catalogue/app";
import { LEVELS, systemOf } from "@pisco-cloud/store/catalogue/words";
import type { GroupId } from "../shelf/shelf.ts";

type H<M> = Html.H<M>;

export const GROUP_DOT: Record<GroupId, string> = {
  installed: "bg-installed",
  ready: "bg-ready",
  free: "bg-free",
  steam: "bg-steam",
  yours: "bg-yours",
  elsewhere: "bg-muted",
};

export const GROUP_SHORT: Record<GroupId, string> = {
  installed: "Installed",
  ready: "Ready",
  free: "Free",
  steam: "Steam",
  yours: "Your file",
  elsewhere: "Elsewhere",
};

export const Dot = <M>(h: H<M>, color: string) =>
  h.span.class("inline-block size-2 shrink-0 rounded-full", color).attr("aria-hidden", "true");

// Over a title card: where the game is, in a word
export const GroupChip = <M>(h: H<M>, group: GroupId) =>
  h.span
    .class(
      "inline-flex items-center gap-1.5 rounded-full bg-black/55 px-2.5 py-1 text-xs font-semibold text-ink backdrop-blur-md",
    )
    .children(Dot(h, GROUP_DOT[group]), GROUP_SHORT[group]);

const GLYPHS = {
  A: "bg-installed text-black",
  B: "bg-[#ff6b6b] text-black",
  Y: "bg-[#f0c75b] text-black",
  menu: "bg-ink text-night",
} as const;

// A pad's button, as the controller mode names it
export const Glyph = <M>(h: H<M>, button: keyof typeof GLYPHS) =>
  h.span
    .class("inline-grid size-6 place-items-center rounded-full text-[11px] font-bold", GLYPHS[button])
    .attr("aria-hidden", "true")
    .children(
      button === "menu"
        ? h.svg
            .class("size-3")
            .attrs({
              viewBox: "0 0 12 12",
              fill: "none",
              stroke: "currentColor",
              "stroke-width": "1.6",
              "stroke-linecap": "round",
            })
            .children(h.path.attr("d", "M2.5 3.5h7M2.5 6h7M2.5 8.5h7"))
        : button,
    );

export const Hint = <M>(h: H<M>, button: keyof typeof GLYPHS, label: string) =>
  h.span.class("flex items-center gap-2").children(Glyph(h, button), label);

const LEVEL_BAR = { plays: "bg-installed", starts: "bg-[#e3a33b]", builds: "bg-[#8b93a1]" } as const;

// How far a game is checked: three bars and the word, as a meter (the store's LevelMark, drawn for the dark)
export const Level = <M>(h: H<M>, app: CatalogueApp, size: "small" | "large" = "small") => {
  const level = app.checked?.level ?? null;

  if (level === null) {
    return null;
  }

  const { label, rank, what } = LEVELS[level];

  return h.span
    .class("inline-flex items-center gap-2 text-ink-2")
    .attrs({
      role: "meter",
      "aria-valuemin": "0",
      "aria-valuemax": "3",
      "aria-valuenow": `${rank}`,
      "aria-label": `Checked: ${label}`,
      title: what,
    })
    .children(
      h.span
        .class("inline-flex gap-[3px]")
        .attr("aria-hidden", "true")
        .children(
          [1, 2, 3].map((n) =>
            h.i.class(
              "block rounded-full",
              size === "large" ? "h-1.5 w-5" : "h-1 w-3.5",
              n <= rank ? LEVEL_BAR[level] : "bg-panel-3",
            ),
          ),
        ),
      label,
    );
};

// The system it was made for, as a dot and its name
export const System = <M>(h: H<M>, app: CatalogueApp) =>
  h.span.class("inline-flex items-center gap-1.5").children(Dot(h, "bg-muted"), systemOf(app).label);
