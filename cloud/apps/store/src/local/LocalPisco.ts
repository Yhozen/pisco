// SPDX-License-Identifier: GPL-2.0-or-later
// Finds the PISCO that runs on this computer. It looks by itself only where that asks the person nothing, and then
// says nothing unless it finds one. Elsewhere it waits for a click.
import { Schema } from "effect";
import { Command, Mount, UiSchema } from "effect/ui";
import { Html } from "effect/ui/html";
import { CheckIcon } from "../components/icons.ts";
import { button } from "../ui/style.ts";
import { AskLocal, MayReach, ReadMayReach } from "@pisco-cloud/local/probe";

const Search = UiSchema.TaggedEnum({
  Silent: {},
  Offered: {},
  Looking: {},
  Found: { version: Schema.String },
  Absent: {},
});

export const LocalPiscoMessage = UiSchema.TaggedEnum({
  ReadMayReach: { may: MayReach },
  ClickedLook: {},
  EndedAskLocal: { version: Schema.NullOr(Schema.String) },
});

export const LocalPisco = Html.component({
  name: "LocalPisco",
  // `offer`: whether the release people have can answer at all.
  props: Schema.Struct({ offer: Schema.Boolean }),
  model: Search,
  message: LocalPiscoMessage,
  restore: false,
}).make({
  init: () => Search.Silent(),
  update: ($, message) => {
    const ask = AskLocal.make().pipe(Command.map((version) => LocalPiscoMessage.EndedAskLocal({ version })));

    return LocalPiscoMessage.match(message, {
      ReadMayReach: ({ may }) => {
        if (may === "granted" || may === "unknown") {
          return $.run(ask);
        }

        return may === "prompt" && $.props.offer ? $.set(Search.Offered()) : $;
      },
      ClickedLook: () => $.set(Search.Looking()).run(ask),
      EndedAskLocal: ({ version }) => {
        if (version !== null) {
          return $.set(Search.Found({ version }));
        }

        return Search.is("Looking")($.model) ? $.set(Search.Absent()) : $;
      },
    });
  },
  view: (h, search) => {
    const look = (label: string) =>
      h.button
        .key("look")
        .class(button())
        .attr("type", "button")
        .on("click", LocalPiscoMessage.ClickedLook())
        .children(label);

    // An offer, a question and a word on what was found
    const offer = "grid justify-items-start gap-3 [&_p]:text-sm/[1.55] [&_p]:text-ink-2";

    // Nothing at all while it looks without asking
    return h.div
      .class("empty:hidden")
      .attrs({ "data-local": "", "aria-live": "polite" })
      .onMount(ReadMayReach().pipe(Mount.map((may) => LocalPiscoMessage.ReadMayReach({ may }))))
      .children(
        Search.match(search, {
          Silent: () => null,
          Offered: () =>
            h.div
              .class(offer)
              .children(
                h.p("Is PISCO running on this computer already? Your browser may ask you before this page looks."),
                look("Look for it"),
              ),
          Looking: () => h.div.class(offer).children(h.p("Looking for PISCO on this computer…")),
          Found: ({ version }) =>
            h.div
              .class(
                "grid grid-cols-[auto_1fr] items-start gap-3 rounded-md border border-rule bg-surface p-4 text-sm/[1.55] [&>svg]:mt-[0.1rem] [&>svg]:size-5 [&>svg]:text-level-plays",
              )
              .children(
                CheckIcon(h),
                h.div(h.b(`PISCO ${version} is running on this computer.`), " You do not need to install it."),
              ),
          Absent: () =>
            h.div
              .class(offer)
              .children(
                h.p(
                  "No PISCO answered. It answers while ",
                  h.code("pisco serve"),
                  " or ",
                  h.code("pisco open"),
                  " runs, and if your browser lets this page ask.",
                ),
                look("Look again"),
              ),
        }),
      );
  },
});
