// SPDX-License-Identifier: GPL-2.0-or-later
// Poster: a frame of our own run when the catalogue has one, or a title card set in type. The catalogue has a picture
// only for apps built from our own sources, so nothing of someone else's game can come through here.
import type { Html } from "effect/ui/html";
import type { CatalogueApp } from "../catalogue/app.ts";
import { systemOf } from "../catalogue/words.ts";
import { dotOf } from "./marks.ts";

export interface PosterOptions {
  // Its corners: a card's (md), a row's (sm), or none where it fills the stage
  readonly corners?: "md" | "sm" | "none" | undefined;
  // In a list's row: the name alone, small
  readonly compact?: boolean | undefined;
  // More classes of the caller's (a shadow, a hover), none that sets the corners or the size's ratio
  readonly class?: string | undefined;
}

const CORNERS = { md: "rounded-md", sm: "rounded-sm", none: "rounded-none size-full" } as const;

// A title card's ground, a little of the system's colour in the dark
const GROUNDS = new Map<string, string>([
  ["xbox", "[--card-bg:#14211a]"],
  ["win32", "[--card-bg:#151c26]"],
  ["win64", "[--card-bg:#171a2a]"],
  ["a2600", "[--card-bg:#2a1a12]"],
  ["a800", "[--card-bg:#2a1714]"],
  ["dos", "[--card-bg:#1c1c1c]"],
  ["ps5", "[--card-bg:#12162c]"],
  ["machine", "[--card-bg:#211d10]"],
  ["linux", "[--card-bg:#211d10]"],
]);

const groundOf = (id: string): string => GROUNDS.get(id) ?? "";

// The ground is the stage's for a picture, and the system's tint for a title card (TITLE): never both, as two
// background classes would race in the CSS.
const frame = (options: PosterOptions) =>
  [
    "@container relative isolate aspect-[16/10] overflow-hidden text-stage-ink",
    CORNERS[options.corners ?? "md"],
    options.class ?? "",
  ].join(" ");

// The lines of a screen, very faint: a sign of a picture to come, not a picture
const TITLE =
  "grid grid-rows-[auto_1fr_auto] bg-(--card-bg,#1d1b17) p-[7%] after:absolute after:inset-0 after:-z-1 after:bg-[repeating-linear-gradient(180deg,rgba(255,255,255,0.035)_0_1px,transparent_1px_4px)] after:opacity-50";

const NAME = "self-end font-serif font-semibold leading-[1.04] tracking-[-0.015em] text-balance";

// A title card with a name only: an app the catalogue does not know (yet)
export const TitleCard = <M>(h: Html.H<M>, name: string, options: PosterOptions = {}) =>
  h.div
    .class(frame(options), TITLE)
    .attr("aria-hidden", "true")
    .children(
      h.span.class(NAME, options.compact === true ? "text-[0.7rem]" : "text-[max(1.05rem,7.2cqi)]").children(name),
    );

export const Poster = <M>(h: Html.H<M>, app: CatalogueApp, options: PosterOptions = {}) => {
  const system = systemOf(app);
  const picture = app.media?.poster ?? null;
  const compact = options.compact === true;

  // A program's poster is its output as text (poster.txt): its title card stands in until the store draws those.
  if (picture?.endsWith(".png") === true) {
    return h.div
      .class(frame(options), "bg-stage")
      .attr("data-system", system.id)
      .children(
        h.img.class("size-full object-cover [image-rendering:pixelated]").attrs({
          src: picture,
          alt: `${app.title}, running in PISCO`,
          width: "640",
          height: "400",
          loading: "lazy",
          decoding: "async",
        }),
      );
  }

  return h.div
    .class(frame(options), TITLE, groundOf(system.id), dotOf(system.id))
    .attrs({ "data-system": system.id, "aria-hidden": "true" })
    .children(
      h.span
        .class(
          "font-mono text-[max(0.65rem,2.4cqi)] leading-none font-medium text-[color-mix(in_oklab,var(--color-stage-ink)_65%,transparent)]",
          compact && "hidden",
        )
        .children(app.year === null ? "" : `${app.year}`),
      h.span
        .class(NAME, compact ? "text-[0.7rem]" : "text-[max(1.05rem,7.2cqi)]")
        .children(
          app.title,
          app.subtitle !== null &&
            h.small
              .class(
                "mt-[0.3em] block font-sans text-[0.6em] leading-[1.3] font-normal tracking-normal text-[color-mix(in_oklab,var(--color-stage-ink)_70%,transparent)]",
              )
              .children(app.subtitle),
        ),
      h.span
        .class(
          "mt-[0.8em] font-mono text-[max(0.6rem,2.1cqi)] leading-none font-medium tracking-[0.06em] text-(--dot) uppercase",
          compact && "hidden",
        )
        .children(system.label),
    );
};
