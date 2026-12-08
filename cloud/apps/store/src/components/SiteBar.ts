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

type Tag = StoreRoute["_tag"];

// The web's pages. On a person's computer (S5: PISCO serves this page) Library takes Get PISCO's place.
const nav = (here: boolean): ReadonlyArray<readonly [Tag, string, string]> => [
  ["Home", StoreRoute.Home.href(), "Home"],
  ["Apps", StoreRoute.Apps.href(), "Apps"],
  ["Check", StoreRoute.Check.href(), "Your file"],
  here ? ["Library", StoreRoute.Library.href(), "Library"] : ["Get", StoreRoute.Get.href(), "Get PISCO"],
];

const links = <M>(h: Html.H<M>, current: Tag, here: boolean) =>
  nav(here).map(([tag, href, text]) =>
    h.a
      .key(tag)
      .attr("href", href)
      .attr("aria-current", tag === current ? "page" : undefined)
      .children(text),
  );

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
      .class("site-bar")
      .onMount(ReadServedHere().pipe(Mount.map((served) => PlaceMessage.ReadServedHere({ version: served }))))
      .children(
        h.div.class("site-bar__inner").children(
          h.a
            .class("wordmark")
            .attr("href", StoreRoute.Home.href())
            .children(h.img.attrs({ src: logo, alt: "", width: "28", height: "28" }), "PISCO"),
          h.nav
            .class("site-nav")
            .attr("aria-label", "Main")
            .children(...links(h, current, here)),
          h.div.class("site-bar__end").children(
            here
              ? h.a
                  .class("place")
                  .attrs({
                    "data-place": "machine",
                    href: StoreRoute.Library.href(),
                    title: `Served by PISCO ${version} from this computer`,
                  })
                  .children("On this computer")
              : h.span
                  .class("place")
                  .attr("data-place", "web")
                  .attr("title", "The store on the web: nothing is installed")
                  .children("On the web"),
            // The browser follows this one itself ("external"): it focuses the box the address names, which is in the
            // page's HTML. The router would only scroll to it when the page is already shown.
            h.a
              .class("button", "button--quiet", "button--icon")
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
      .class("tab-bar")
      .attr("aria-label", "Main, at the bottom")
      .onMount(ReadServedHere().pipe(Mount.map((served) => PlaceMessage.ReadServedHere({ version: served }))))
      .children(...links(h, h.props.current, version !== null)),
});

export const SiteFoot = <M>(h: Html.H<M>) =>
  h.footer
    .class("site-foot")
    .children(
      h.div
        .class("page", "site-foot__grid")
        .children(
          h.p.children(
            "PISCO rebuilds programs made for other machines so they run in a browser tab, or on your computer. ",
            "We never host a game, and a file you give PISCO never leaves your computer.",
          ),
          h.p
            .class("row")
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
