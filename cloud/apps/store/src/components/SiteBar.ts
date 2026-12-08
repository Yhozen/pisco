// SPDX-License-Identifier: GPL-2.0-or-later
// SiteBar, TabBar and SiteFoot: the frame of every page, as the mocks draw them (docs/design/store/store.js).
// The mocks' orange dot beside the word was a stand-in for the logo; here it is the logo.
import { Schema } from "effect";
import { Mount, UiSchema } from "effect/ui";
import { Html } from "effect/ui/html";
import { ReadServedHere } from "@pisco-cloud/local/probe";
import logo from "../../../../../docs/img/pisco.png";
import { StoreRoute } from "../routes.ts";
import { SearchIcon } from "./icons.ts";
import { ThemeSwitch } from "./ThemeSwitch.ts";
import { button, page, row } from "../ui/style.ts";

type Tag = StoreRoute["_tag"];

// The web's pages. On a person's computer (S5: PISCO serves this page) Library takes Get PISCO's place.
const nav = (here: boolean): ReadonlyArray<readonly [Tag, string, string]> => [
  ["Home", StoreRoute.Home.href(), "Home"],
  ["Apps", StoreRoute.Apps.href(), "Apps"],
  ["Check", StoreRoute.Check.href(), "Your file"],
  here ? ["Library", StoreRoute.Library.href(), "Library"] : ["Get", StoreRoute.Get.href(), "Get PISCO"],
];

// The page's own link is marked; the rest are quieter until hovered.
const links = <M>(h: Html.H<M>, current: Tag, here: boolean, style: string) =>
  nav(here).map(([tag, href, text]) =>
    h.a
      .key(tag)
      .class(style)
      .attr("href", href)
      .attr("aria-current", tag === current ? "page" : undefined)
      .children(text),
  );

// Where the page is, as a pill with a light: grey on the web, green on this computer
const PLACE =
  "hidden items-center gap-[0.45em] whitespace-nowrap rounded-full border border-rule px-[0.6em] py-[0.3em] text-xs text-muted desk:inline-flex before:size-[0.45em] before:rounded-full";

// Where the page is: on the web until PISCO answers from this page's own origin. Asked once, when it is shown.
const Place = Schema.NullOr(Schema.String);

const PlaceMessage = UiSchema.TaggedEnum({ ReadServedHere: { version: Schema.NullOr(Schema.String) } });

// The link of the bar a page is under.
export const Section = Schema.Literals(["Home", "Apps", "App", "Check", "Get", "Library", "Build", "NotFound"]);

const props = Schema.Struct({ current: Section });

export const SiteBar = Html.component({
  name: "SiteBar",
  props,
  model: Place,
  message: PlaceMessage,
}).make({
  init: () => null,
  update: {
    ReadServedHere: ($, { version }) => $.set(version),
  },
  view: (h, version) => {
    const { current } = h.props;
    const here = version !== null;

    return h.header
      .class(
        "sticky top-0 z-20 bg-bar shadow-[0_1px_0_color-mix(in_oklab,var(--color-rule)_70%,transparent)] backdrop-blur-[16px] backdrop-saturate-[1.8] print:hidden",
      )
      .onMount(ReadServedHere().pipe(Mount.map((served) => PlaceMessage.ReadServedHere({ version: served }))))
      .children(
        h.div.class(page, "flex h-14 items-center gap-3 desk:gap-6").children(
          h.a
            .class(
              "inline-flex items-center gap-2 text-[1.05rem] leading-none font-bold tracking-[0.06em] no-underline",
            )
            .attr("href", StoreRoute.Home.href())
            .children(h.img.attrs({ src: logo, alt: "", width: "28", height: "28" }), "PISCO"),
          h.nav
            .class("hidden gap-1 desk:flex")
            .attr("aria-label", "Main")
            .children(
              ...links(
                h,
                current,
                here,
                "rounded-sm px-3 py-2 text-sm font-medium text-ink-2 no-underline transition-colors duration-(--t-fast) hover:text-ink aria-[current=page]:bg-surface-2 aria-[current=page]:text-ink",
              ),
            ),
          h.div.class("ml-auto flex items-center gap-2").children(
            here
              ? h.a
                  .class(PLACE, "no-underline before:bg-level-plays hover:text-ink")
                  .attrs({
                    "data-place": "machine",
                    href: StoreRoute.Library.href(),
                    title: `Served by PISCO ${version} from this computer`,
                  })
                  .children("On this computer")
              : h.span
                  .class(PLACE, "before:bg-muted")
                  .attr("data-place", "web")
                  .attr("title", "The store on the web: nothing is installed")
                  .children("On the web"),
            // The browser follows this one itself ("external"): it focuses the box the address names, which is in the
            // page's HTML. The router would only scroll to it when the page is already shown.
            h.a
              .class(button("quiet", "icon"))
              .attr("rel", "external")
              .attr("href", `${StoreRoute.Apps.href()}#search`)
              .attr("aria-label", "Search apps")
              .children(SearchIcon(h)),
            ThemeSwitch(h, { key: "theme" }),
          ),
        ),
      );
  },
});

// The same links at the bottom of a phone's screen, where the SiteBar has no room for them.
export const TabBar = Html.component({
  name: "TabBar",
  props,
  model: Place,
  message: PlaceMessage,
}).make({
  init: () => null,
  update: {
    ReadServedHere: ($, { version }) => $.set(version),
  },
  view: (h, version) =>
    h.nav
      .class(
        "fixed inset-x-0 bottom-0 z-20 flex justify-around bg-bar px-2 pt-1 pb-[calc(0.25rem+env(safe-area-inset-bottom))] shadow-[0_-1px_0_color-mix(in_oklab,var(--color-rule)_70%,transparent)] backdrop-blur-[16px] backdrop-saturate-[1.8] desk:hidden print:hidden",
      )
      .attr("aria-label", "Main, at the bottom")
      .onMount(ReadServedHere().pipe(Mount.map((served) => PlaceMessage.ReadServedHere({ version: served }))))
      .children(
        ...links(
          h,
          h.props.current,
          version !== null,
          "flex-1 rounded-sm py-2 text-center text-xs font-medium text-muted no-underline aria-[current=page]:text-ink",
        ),
      ),
});

export const SiteFoot = <M>(h: Html.H<M>) =>
  h.footer
    .class("mt-12 border-t border-rule pt-8 pb-18 text-sm text-muted")
    .children(
      h.div
        .class(page, "flex flex-wrap justify-between gap-x-12 gap-y-6")
        .children(
          h.p
            .class("max-w-[34em]")
            .children(
              "PISCO rebuilds programs made for other machines so they run in a browser tab, or on your computer. ",
              "We never host a game, and a file you give PISCO never leaves your computer.",
            ),
          h.p
            .class(row, "[&_a]:text-ink-2")
            .children(
              h.a.attr("href", "https://github.com/Yhozen/pisco").children("Source code"),
              h.a
                .attr("href", "https://github.com/Yhozen/pisco/blob/main/docs/how-it-works.md")
                .children("How it works"),
              h.a.attr("href", "https://yhozen.github.io/pisco/").children("Changelog"),
              h.a.attr("href", "https://github.com/Yhozen/pisco/blob/main/docs/status.md").children("What runs"),
            ),
        ),
    );
