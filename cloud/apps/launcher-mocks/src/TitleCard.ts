// SPDX-License-Identifier: GPL-2.0-or-later
// A game's title card: its name set in type over its colours and a motif of ours. The launcher shows no art of a game
// we do not build; Doom's card is a frame PISCO drew.
import doomFrame from "../../../../docs/design/store/media/doom-frame.png";
import type { Html } from "effect/ui/html";
import type { Game } from "./games.ts";

type H<M> = Html.H<M>;

const float = "animate-drift [transform-box:fill-box]";

const motif = <M>(h: H<M>, g: Game) => {
  const ink = g.art.ink;

  switch (g.art.motif) {
    case "portals":
      return [
        h.g.class(float).children(
          h.ellipse
            .class("blur-[3px]")
            .attrs({ cx: "62", cy: "118", rx: "30", ry: "52", fill: "none", stroke: "#3fa9ff", "stroke-width": "8" }),
          h.ellipse.attrs({
            cx: "62",
            cy: "118",
            rx: "30",
            ry: "52",
            fill: "#3fa9ff",
            "fill-opacity": "0.08",
            stroke: "#9fd6ff",
            "stroke-width": "2.5",
          }),
        ),
        h.g.class(float, "motif-late").children(
          h.ellipse
            .class("blur-[3px]")
            .attrs({ cx: "142", cy: "96", rx: "26", ry: "46", fill: "none", stroke: "#ff8a3d", "stroke-width": "8" }),
          h.ellipse.attrs({
            cx: "142",
            cy: "96",
            rx: "26",
            ry: "46",
            fill: "#ff8a3d",
            "fill-opacity": "0.08",
            stroke: "#ffc59a",
            "stroke-width": "2.5",
          }),
        ),
        h.path.attrs({ d: "M0 200 L200 176 L200 300 L0 300Z", fill: "#000", "fill-opacity": "0.35" }),
      ];
    case "paint":
      return [
        h.g
          .class("mix-blend-multiply")
          .children(
            h.circle.class(float).attrs({ cx: "70", cy: "92", r: "52", fill: "#ff5b2e", "fill-opacity": "0.85" }),
            h.circle
              .class(float, "motif-late")
              .attrs({ cx: "130", cy: "78", r: "40", fill: "#2f8f5b", "fill-opacity": "0.85" }),
            h.circle.class(float).attrs({ cx: "118", cy: "140", r: "46", fill: "#2f6fd6", "fill-opacity": "0.85" }),
            h.circle.attrs({ cx: "40", cy: "160", r: "7", fill: "#ff5b2e" }),
            h.circle.attrs({ cx: "168", cy: "40", r: "5", fill: "#2f6fd6" }),
            h.circle.attrs({ cx: "160", cy: "176", r: "4", fill: "#2f8f5b" }),
          ),
      ];
    case "rocks": {
      const rocks = [
        [30, 40, 14],
        [150, 60, 22],
        [100, 130, 34],
        [40, 190, 18],
        [170, 160, 10],
        [70, 90, 6],
        [160, 220, 26],
      ] as const;

      return [
        ...Array.from({ length: 40 }, (_, i) =>
          h.circle.attrs({
            cx: `${(i * 73) % 200}`,
            cy: `${(i * 131) % 300}`,
            r: "0.8",
            fill: "#fff",
            "fill-opacity": "0.5",
          }),
        ),
        ...rocks.map(([x, y, r]) =>
          h.circle.attrs({
            cx: `${x}`,
            cy: `${y}`,
            r: `${r}`,
            fill: "none",
            stroke: "#c6d0ff",
            "stroke-opacity": "0.55",
            "stroke-width": "1.5",
          }),
        ),
        h.path
          .class(float)
          .attrs({ d: "M88 196 l12 -30 l12 30 l-12 -8z", fill: "none", stroke: "#fff", "stroke-width": "2" }),
      ];
    }

    case "chambers":
      return [
        ...Array.from({ length: 7 }, (_, i) => {
          const p = 8 + i * 14;

          return h.rect.attrs({
            x: `${p}`,
            y: `${p * 1.2}`,
            width: `${200 - 2 * p}`,
            height: `${240 - 2.4 * p}`,
            fill: "none",
            stroke: ink,
            "stroke-opacity": `${0.08 + i * 0.03}`,
            "stroke-width": "1.5",
          });
        }),
        h.rect.class(float).attrs({ x: "86", y: "104", width: "28", height: "28", fill: "#ff5b2e" }),
      ];
    case "moon":
      return [
        h.circle.attrs({ cx: "132", cy: "80", r: "46", fill: ink, "fill-opacity": "0.06" }),
        h.circle.class(float).attrs({
          cx: "132",
          cy: "80",
          r: "46",
          fill: "none",
          stroke: ink,
          "stroke-opacity": "0.7",
          "stroke-width": "1.5",
        }),
        h.path.attrs({ d: "M0 176 Q50 150 100 170 T200 160 L200 300 L0 300Z", fill: "#000", "fill-opacity": "0.45" }),
        h.path.attrs({
          d: "M30 176 l6 -38 l6 38 M78 168 l4 -24 l4 24",
          stroke: ink,
          "stroke-opacity": "0.35",
          fill: "none",
        }),
      ];
    case "stripes":
      return [
        ...Array.from({ length: 30 }, (_, i) =>
          h.path.attrs({
            d: `M${(i - 10) * 22} 0 l120 300`,
            stroke: "#000",
            "stroke-opacity": "0.18",
            "stroke-width": "9",
          }),
        ),
        h.circle.attrs({
          cx: "150",
          cy: "56",
          r: "20",
          fill: "none",
          stroke: ink,
          "stroke-opacity": "0.5",
          "stroke-width": "2",
        }),
      ];
    case "maze": {
      const cell = 200 / 9;
      let seed = 7;
      const next = () => (seed = (seed * 9301 + 49_297) % 233_280) / 233_280;
      let d = "";

      for (let y = 0; y < 13; y++) {
        for (let x = 0; x < 9; x++) {
          d += next() > 0.5 ? `M${x * cell} ${y * cell} h${cell}` : `M${x * cell} ${y * cell} v${cell}`;
        }
      }

      return [
        h.path.attrs({
          d,
          stroke: "#ff7ad9",
          "stroke-opacity": "0.5",
          "stroke-width": "2.2",
          "stroke-linecap": "round",
          fill: "none",
        }),
        h.circle.class(float).attrs({ cx: `${cell * 4.5}`, cy: `${cell * 4.5}`, r: "5", fill: "#fff" }),
      ];
    }

    case "pyramid":
      return [
        ...Array.from({ length: 8 }, (_, i) => {
          const w = 180 - i * 22;

          return h.rect.attrs({
            x: `${(200 - w) / 2}`,
            y: `${196 - i * 16}`,
            width: `${w}`,
            height: "16",
            fill: ink,
            "fill-opacity": `${0.1 + i * 0.05}`,
          });
        }),
        h.rect.class(float).attrs({ x: "94", y: "60", width: "12", height: "18", fill: ink }),
      ];
    case "frame":
      return [];
  }
};

const faces = {
  sans: "font-extrabold tracking-[-0.03em]",
  serif: "font-serif font-semibold tracking-[-0.01em]",
  mono: "font-mono font-bold tracking-[-0.04em]",
  wide: "font-black uppercase tracking-[0.04em]",
} as const;

export interface CardOptions {
  readonly wide?: boolean | undefined;
  // a view-transition-name, so the card morphs into its place on the next page
  readonly vt?: string | undefined;
  readonly class?: string | undefined;
  // the art alone, without the type: a backdrop or a page's header, where the title is set beside it
  readonly bare?: boolean | undefined;
}

export const TitleCard = <M>(h: H<M>, g: Game, options: CardOptions = {}) => {
  const frame = g.art.motif === "frame";
  const wide = options.wide === true;

  return h.div
    .class(
      "@container relative isolate overflow-hidden rounded-[10px] bg-[linear-gradient(160deg,var(--a),var(--b))] text-(--ink)",
      "shadow-[inset_0_0_0_1px_rgb(255_255_255/0.06)]",
      wide ? "aspect-video" : "aspect-[2/3]",
      options.class,
    )
    .style({ "--a": g.art.a, "--b": g.art.b, "--ink": g.art.ink, viewTransitionName: options.vt })
    .attr("aria-hidden", "true")
    .children(
      frame
        ? [
            h.img
              .class("absolute inset-0 -z-20 size-full object-cover [image-rendering:pixelated]")
              .attrs({ src: doomFrame, alt: "" }),
            h.div.class("absolute inset-0 -z-10 bg-linear-to-b from-black/5 from-30% to-black/80"),
          ]
        : h.svg
            .class("absolute inset-0 -z-10 size-full")
            .attrs({ viewBox: wide ? "0 40 200 112" : "0 0 200 300", preserveAspectRatio: "xMidYMid slice" })
            .children(motif(h, g)),
      options.bare !== true && [
        h.span
          .class("absolute top-[7%] left-[9%] font-mono text-[4.6cqi] font-semibold tracking-[0.08em] opacity-75")
          .children(`${g.year}`),
        h.div
          .class("absolute inset-x-[9%] bottom-[8%] grid gap-[0.25em]")
          .children(
            h.h3
              .class(
                "m-0 leading-[0.95] text-balance",
                g.art.face === "wide"
                  ? wide
                    ? "text-[6.5cqi]"
                    : "text-[11cqi]"
                  : wide
                    ? "text-[8cqi]"
                    : "text-[15cqi]",
                faces[g.art.face],
              )
              .children(g.title),
            g.sub !== undefined &&
              h.span.class("font-medium opacity-80", wide ? "text-[2.6cqi]" : "text-[5.4cqi]").children(g.sub),
          ),
      ],
    );
};
