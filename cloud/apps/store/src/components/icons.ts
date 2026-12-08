// SPDX-License-Identifier: GPL-2.0-or-later
// The mocks' icons (docs/design/store/store.js, ICON): one stroke weight, drawn in the text's colour, decorative.
import type { Html } from "effect/ui/html";

// An icon is the text's size unless a caller says another.
const icon = <M>(h: Html.H<M>, size = "size-[1.1em]") =>
  h.svg.class(size, "flex-none").attrs({
    viewBox: "0 0 24 24",
    fill: "none",
    stroke: "currentColor",
    "stroke-width": "1.75",
    "stroke-linecap": "round",
    "stroke-linejoin": "round",
    "aria-hidden": "true",
  });

export const SearchIcon = <M>(h: Html.H<M>) =>
  icon(h).children(h.circle.attrs({ cx: "11", cy: "11", r: "7" }), h.path.attr("d", "m20 20-3.5-3.5"));

export const SunIcon = <M>(h: Html.H<M>) =>
  icon(h).children(
    h.circle.attrs({ cx: "12", cy: "12", r: "4" }),
    h.path.attr(
      "d",
      "M12 2v2M12 20v2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M2 12h2M20 12h2M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4",
    ),
  );

export const MoonIcon = <M>(h: Html.H<M>) =>
  icon(h).children(h.path.attr("d", "M20 14.5A8 8 0 0 1 9.5 4a8 8 0 1 0 10.5 10.5Z"));

export const CopyIcon = <M>(h: Html.H<M>) =>
  icon(h).children(
    h.rect.attrs({ x: "9", y: "9", width: "11", height: "11", rx: "2" }),
    h.path.attr("d", "M5 15V5a2 2 0 0 1 2-2h8"),
  );

export const ShareIcon = <M>(h: Html.H<M>) =>
  icon(h).children(
    h.path.attr("d", "M12 15V3M7.5 7.5 12 3l4.5 4.5"),
    h.path.attr("d", "M5 12v7a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2v-7"),
  );

export const CheckIcon = <M>(h: Html.H<M>) =>
  icon(h).attr("stroke-width", "2.2").children(h.path.attr("d", "m5 12.5 4.5 4.5L19 7.5"));

export const DropIcon = <M>(h: Html.H<M>) =>
  icon(h, "size-10 text-muted")
    .attr("stroke-width", "1.5")
    .children(
      h.path.attr("d", "M12 4v11M7.5 10.5 12 15l4.5-4.5"),
      h.path.attr("d", "M4 16v3a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-3"),
    );

export const PlayIcon = <M>(h: Html.H<M>) =>
  h.svg.attrs({ viewBox: "0 0 24 24", "aria-hidden": "true" }).children(
    h.path.attrs({
      d: "M7 4.5v15a1 1 0 0 0 1.5.86l12.5-7.5a1 1 0 0 0 0-1.72L8.5 3.64A1 1 0 0 0 7 4.5Z",
      fill: "currentColor",
    }),
  );

export const RestartIcon = <M>(h: Html.H<M>) =>
  icon(h).children(h.path.attr("d", "M4 12a8 8 0 1 0 2.4-5.7L4 8.5"), h.path.attr("d", "M4 4v4.5h4.5"));

export const FullScreenIcon = <M>(h: Html.H<M>) =>
  icon(h).children(h.path.attr("d", "M4 9V4h5M20 9V4h-5M4 15v5h5M20 15v5h-5"));

export const StopIcon = <M>(h: Html.H<M>) =>
  icon(h).children(h.rect.attrs({ x: "6", y: "6", width: "12", height: "12", rx: "1.5" }));

export const KeyboardIcon = <M>(h: Html.H<M>) =>
  icon(h).children(
    h.rect.attrs({ x: "2.5", y: "6", width: "19", height: "12", rx: "2" }),
    h.path.attr("d", "M6 10h.01M10 10h.01M14 10h.01M18 10h.01M7 14h10"),
  );

export const ShieldIcon = <M>(h: Html.H<M>) =>
  icon(h).children(
    h.path.attr("d", "M12 3 5 6v5c0 4.5 3 8.5 7 10 4-1.5 7-5.5 7-10V6z"),
    h.path.attr("d", "m9 12 2 2 4-4"),
  );
