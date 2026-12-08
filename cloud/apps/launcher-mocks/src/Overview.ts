// SPDX-License-Identifier: GPL-2.0-or-later
// The mocks' first page: the three directions, side by side, each a link into it.
import logo from "../../../../docs/img/pisco.png";
import type { Html } from "effect/ui/html";
import { byName } from "./games.ts";
import { MockRoute } from "./routes.ts";
import { TitleCard } from "./TitleCard.ts";

const DIRECTIONS = [
  {
    href: MockRoute.Shelf.href({}),
    name: "A · Shelf",
    from: "After RecompLauncher",
    what: "A desktop library for a mouse: rows of title cards by what a click takes, the last game played on top, a game's page sliding in from the side.",
    cards: ["narbacular-drop", "doom", "tag"],
  },
  {
    href: MockRoute.Couch.href({}),
    name: "B · Couch",
    from: "After SteamOS's gaming mode",
    what: "A controller from the sofa: one row, a focus that glides, the game's colours filling the screen, the buttons named at the bottom.",
    cards: ["doom", "daggerfall", "ez-asteroids"],
  },
  {
    href: MockRoute.Cases.href({}),
    name: "C · Cases",
    from: "Our own",
    what: "Ten games as cases on a shelf: the one in focus is pulled out and turned to its face. A small library looks full, not empty.",
    cards: ["desire", "mohaa", "montezumas-revenge-2600"],
  },
] as const;

export const Overview = <M>(h: Html.H<M>) =>
  h.main.class("mx-auto min-h-dvh max-w-6xl px-8 py-14").children(
    h.header
      .class("mb-12 flex items-center gap-3")
      .children(
        h.img.class("size-8").attrs({ src: logo, alt: "" }),
        h.div(
          h.h1.class("m-0 text-2xl font-bold tracking-tight").children("PISCO Play: three directions"),
          h.p
            .class("m-0 text-sm text-muted")
            .children(
              "Mocks in Effect UI's kit and Tailwind. The games are the catalogue's; the times were measured. Arrows, Enter and Esc work in each.",
            ),
        ),
      ),
    h.div.class("grid gap-6 md:grid-cols-3").children(
      DIRECTIONS.map((d, i) =>
        h.a
          .key(d.href)
          .class(
            "group grid animate-rise gap-5 rounded-2xl bg-panel p-6 no-underline ring-1 ring-white/5",
            "transition-[translate,box-shadow] duration-500 ease-out-expo hover:-translate-y-1 hover:shadow-2xl hover:ring-white/15",
          )
          .style({ animationDelay: `${i * 80}ms` })
          .attr("href", d.href)
          .children(
            h.div
              .class("relative h-56")
              .children(
                d.cards.map((name, j) =>
                  h.div
                    .class(
                      "absolute top-0 w-32 transition-transform duration-700 ease-out-expo",
                      [
                        "left-2 -rotate-6 group-hover:-translate-x-2 group-hover:-rotate-9",
                        "left-1/2 z-10 -translate-x-1/2 group-hover:-translate-y-2",
                        "right-2 rotate-6 group-hover:translate-x-2 group-hover:rotate-9",
                      ][j],
                    )
                    .children(TitleCard(h, byName(name), { class: "shadow-xl" })),
                ),
              ),
            h.div(
              h.p.class("m-0 text-xs font-semibold tracking-widest text-power uppercase").children(d.from),
              h.h2.class("mt-1 mb-2 text-xl font-bold tracking-tight").children(d.name),
              h.p.class("m-0 text-sm leading-relaxed text-ink-2").children(d.what),
            ),
          ),
      ),
    ),
  );
