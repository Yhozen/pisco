// SPDX-License-Identifier: GPL-2.0-or-later
// What the three directions share: the marks, the consent, a build's progress and the player. The kit draws the
// behaviour (Dialog, Progress); Tailwind the look.
import doomFrame from "../../../../docs/design/store/media/doom-frame.png";
import type { Html } from "effect/ui/html";
import { Dialog, Progress } from "effect/ui/kit";
import { about, LEVELS, STATES, stepAt } from "./games.ts";
import type { Game, Level } from "./games.ts";

type H<M> = Html.H<M>;

// How far a game is checked: three bars, as the store's level meter
export const LevelBar = <M>(h: H<M>, level: Level, size: "sm" | "md" = "sm") =>
  h.span
    .class("inline-flex items-center gap-[3px] align-middle")
    .attrs({ role: "img", "aria-label": `Checked: ${LEVELS[level].label}` })
    .children(
      [1, 2, 3].map((n) =>
        h.i.class(
          "block rounded-full",
          size === "sm" ? "h-1 w-3.5" : "h-1.5 w-5",
          n <= LEVELS[level].n ? { plays: "bg-plays", starts: "bg-starts", builds: "bg-builds" }[level] : "bg-panel-3",
        ),
      ),
    );

export const Dot = <M>(h: H<M>, color: string) => h.span.class("inline-block size-2 shrink-0 rounded-full", color);

export const StateChip = <M>(h: H<M>, g: Game) =>
  h.span
    .class(
      "inline-flex items-center gap-1.5 rounded-full bg-black/55 px-2.5 py-1 text-xs font-semibold text-ink backdrop-blur-md",
    )
    .children(Dot(h, STATES[g.state].dot), STATES[g.state].short);

// What a click will cost, before it costs it
const consentWords = (g: Game) =>
  g.state === "free"
    ? {
        title: `Get ${g.title} from ${g.download?.from}?`,
        lines: [
          `${g.download?.size} from its maker, checked against the catalogue before anything runs.`,
          `Then PISCO builds it here: ${about(g.build ?? 0)}, once. ${g.size} in your library after.`,
        ],
        yes: "Download and build",
      }
    : {
        title: `Choose your copy of ${g.title}`,
        lines: [
          "The installer or the folder you have. PISCO checks it here; it never leaves this computer.",
          `Then it builds: ${about(g.build ?? 0)}, once.`,
        ],
        yes: "Choose a file…",
      };

export const ConsentDialog = <M>(
  h: H<M>,
  options: { readonly game: Game | null; readonly onYes: M; readonly onNo: M; readonly place: "center" | "bottom" },
) => {
  const g = options.game;
  const words = g === null ? null : consentWords(g);

  return Dialog(h, {
    props: { open: g !== null },
    onEmit: { RequestedOpen: () => undefined, RequestedClose: () => options.onNo, Settled: () => undefined },
    view: (dialog) =>
      h.div
        .class("contents")
        .children(
          dialog
            .portal(h.div)
            ?.children(
              dialog.backdrop(
                h.div.class(
                  "fixed inset-0 z-50 bg-black/60 backdrop-blur-sm transition-opacity duration-300 ease-out-expo",
                  "data-starting-style:opacity-0 data-ending-style:opacity-0",
                ),
              ),
              dialog
                .viewport(
                  h.div.class(
                    "fixed inset-0 z-50 grid p-6",
                    options.place === "center" ? "place-items-center" : "items-end justify-items-center",
                  ),
                )
                .children(
                  dialog
                    .popup(
                      h.div.class(
                        "w-full max-w-lg rounded-2xl bg-panel p-7 shadow-2xl ring-1 ring-white/10 outline-none",
                        "transition-[opacity,translate,scale] duration-[420ms] ease-out-expo",
                        "data-starting-style:opacity-0 data-ending-style:opacity-0",
                        options.place === "center"
                          ? "data-starting-style:scale-95 data-ending-style:scale-95"
                          : "data-starting-style:translate-y-8 data-ending-style:translate-y-8",
                      ),
                    )
                    .children(
                      words !== null && [
                        dialog.title(h.h2.class("m-0 text-xl font-bold tracking-tight")).children(words.title),
                        dialog
                          .description(h.p.class("mt-3 mb-0 text-sm leading-relaxed text-ink-2"))
                          .children(words.lines[0]),
                        h.p.class("mt-2 mb-0 text-sm leading-relaxed text-ink-2").children(words.lines[1]),
                        h.div
                          .class("mt-6 flex justify-end gap-3")
                          .children(
                            dialog
                              .close(
                                h.button.class(
                                  "rounded-full px-5 py-2.5 text-sm font-semibold text-ink-2 hover:bg-white/5",
                                ),
                              )
                              .children("Not now"),
                            dialog
                              .initialFocus(h.button)
                              .class(
                                "rounded-full bg-power px-5 py-2.5 text-sm font-semibold text-white shadow-[0_8px_24px_-8px] shadow-power",
                                "transition-transform duration-150 ease-spring outline-none hover:scale-[1.03] focus-visible:ring-2 focus-visible:ring-white focus-visible:ring-offset-2 focus-visible:ring-offset-panel active:scale-[0.98]",
                              )
                              .on("click", options.onYes)
                              .children(words.yes),
                          ),
                      ],
                    ),
                ),
            ),
        ),
  });
};

// A build's steps, as they come: done, the one under way, what is left
export const BuildSteps = <M>(h: H<M>, g: Game, progress: number, options: { readonly compact?: boolean } = {}) => {
  const { steps, index, step, within } = stepAt(g, progress);

  const detail =
    step.parts !== undefined ? ` · ${Math.min(step.parts, Math.floor(within * step.parts) + 1)} of ${step.parts}` : "";

  return h.div.class("grid gap-4").children(
    Progress(h, {
      props: { value: Math.round(progress * 100), valueText: `${step.label}${detail}` },
      view: (bar) =>
        bar
          .root(h.div.class("grid gap-2"))
          .children(
            h.div
              .class("flex items-baseline justify-between gap-4 text-sm")
              .children(
                bar
                  .label(h.span.class("font-semibold text-ink"))
                  .children(step.label, h.span.class("font-normal text-muted").children(detail)),
                h.span.class("font-mono text-xs text-muted tabular-nums").children(`${Math.round(progress * 100)}%`),
              ),
            bar
              .track(h.div.class("relative h-1.5 overflow-hidden rounded-full bg-white/10"))
              .children(
                bar
                  .indicator(
                    h.div.class(
                      "relative overflow-hidden rounded-full bg-linear-to-r from-power to-power-2 transition-[width] duration-200 ease-linear",
                    ),
                  )
                  .children(
                    h.span.class(
                      "absolute inset-y-0 left-0 w-1/2 animate-sheen bg-linear-to-r from-transparent via-white/40 to-transparent",
                    ),
                  ),
              ),
          ),
    }),
    options.compact !== true &&
      h.ol.class("m-0 grid list-none gap-2.5 p-0 text-sm").children(
        steps.map((s, i) =>
          h.li
            .key(s.id)
            .class(
              "flex items-center gap-3 transition-colors duration-300",
              i < index ? "text-ink-2" : i === index ? "text-ink" : "text-muted/60",
            )
            .children(
              h.span
                .class(
                  "grid size-5 place-items-center rounded-full text-[10px] font-bold transition-all duration-300 ease-out-expo",
                  i < index
                    ? "bg-installed/20 text-installed"
                    : i === index
                      ? "bg-power/20 text-power ring-2 ring-power/40"
                      : "bg-white/5",
                )
                .children(
                  i < index ? "✓" : i === index ? h.span.class("size-1.5 animate-breathe rounded-full bg-power") : "",
                ),
              s.label,
            ),
        ),
      ),
    h.p
      .class("m-0 text-xs text-muted")
      .children(
        `Measured: ${about(g.build ?? 0)} for this game, once. The first game also gets the compiler (217 s on an M1).`,
      ),
  );
};

// The player, standing in: Doom's frame for Doom, a dark screen with the title for the others
export const Player = <M>(h: H<M>, g: Game, options: { readonly vt?: string } = {}) =>
  h.div
    .class("fixed inset-0 z-[60] grid animate-fade place-items-center bg-black")
    .style({ viewTransitionName: options.vt })
    .children(
      g.name === "doom"
        ? h.img
            .class("size-full object-contain [image-rendering:pixelated]")
            .attrs({ src: doomFrame, alt: "Doom, as PISCO draws it" })
        : h.div
            .class("text-center")
            .children(
              h.h2.class("m-0 text-4xl font-bold tracking-tight").children(g.title),
              h.p.class("mt-2 text-muted").children("The game runs here, the whole window."),
            ),
      h.div
        .class(
          "absolute top-5 left-1/2 flex -translate-x-1/2 items-center gap-2.5 rounded-full bg-black/60 px-4 py-2 text-xs text-ink-2 backdrop-blur-md",
          "animate-[fade_600ms_var(--ease-out-expo)_reverse_both_2.6s]",
        )
        .children(
          "Hold ",
          h.kbd.class("rounded bg-white/10 px-1.5 py-0.5 font-sans").children("Esc"),
          " to leave · it waits for your save",
        ),
    );

// The buttons of a pad, as glyphs
export const Glyph = <M>(h: H<M>, button: "A" | "B" | "X" | "Y" | "menu") =>
  h.span
    .class(
      "inline-grid size-6 place-items-center rounded-full text-[11px] font-bold",
      {
        A: "bg-installed text-black",
        B: "bg-[#ff6b6b] text-black",
        X: "bg-free text-black",
        Y: "bg-[#f0c75b] text-black",
        menu: "bg-ink text-night",
      }[button],
    )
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
              "aria-hidden": "true",
            })
            .children(h.path.attr("d", "M2.5 3.5h7M2.5 6h7M2.5 8.5h7"))
        : button,
    );

export const Devices = <M>(h: H<M>, g: Game) =>
  h.span
    .class("text-muted")
    .children(g.devices.map((d) => ({ keyboard: "Keyboard", mouse: "Mouse", gamepad: "Controller" })[d]).join(" · "));
