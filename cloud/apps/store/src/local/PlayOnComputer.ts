// SPDX-License-Identifier: GPL-2.0-or-later
// A game's way to the launcher: when PISCO answers from this computer, "Play on this computer" opens the launcher at
// the game, which starts it at once. It looks only where that asks the person nothing (as LocalPisco does), and says
// nothing until PISCO answers.
import { Schema } from "effect";
import { Command, Mount, UiSchema } from "effect/ui";
import { Html } from "effect/ui/html";
import { AskLocal, MayReach, ReadMayReach } from "@pisco-cloud/local/probe";
import { PlayIcon } from "../components/icons.ts";
import { button, card, small } from "../ui/style.ts";

// PISCO's one address on a person's computer (docs/spec/local.md#where), and the launcher below it.
const launcher = "http://127.0.0.1:7472/launcher";

export const launcherAt = (name: string): string => `${launcher}/game/${encodeURIComponent(name)}?then=play`;

// The address PISCO Play (the launcher's own window) takes from the system, when it is installed.
export const piscoLink = (name: string): string => `pisco://play/${encodeURIComponent(name)}`;

const Found = UiSchema.TaggedEnum({
  Silent: {},
  Here: { version: Schema.String },
});

export const PlayOnComputerMessage = UiSchema.TaggedEnum({
  ReadMayReach: { may: MayReach },
  EndedAskLocal: { version: Schema.NullOr(Schema.String) },
});

export const PlayOnComputer = Html.component({
  name: "PlayOnComputer",
  props: Schema.Struct({ name: Schema.String, title: Schema.String }),
  model: Found,
  message: PlayOnComputerMessage,
  restore: false,
}).make({
  init: () => Found.Silent(),
  update: ($, message) =>
    PlayOnComputerMessage.match(message, {
      ReadMayReach: ({ may }) =>
        may === "granted" || may === "unknown"
          ? $.run(AskLocal.make().pipe(Command.map((version) => PlayOnComputerMessage.EndedAskLocal({ version }))))
          : $,
      EndedAskLocal: ({ version }) => (version === null ? $.set(Found.Silent()) : $.set(Found.Here({ version }))),
    }),
  view: (h, found) =>
    h.div
      // Nothing, until PISCO answers
      .class("empty:hidden")
      .attr("aria-live", "polite")
      .onMount(ReadMayReach().pipe(Mount.map((may) => PlayOnComputerMessage.ReadMayReach({ may }))))
      .children(
        Found.match(found, {
          Silent: () => null,
          Here: ({ version }) =>
            h.div
              .class(card, "grid gap-4 p-6")
              .children(
                h.a
                  .class(button("power", "lg"), "w-full [&>svg]:size-[1.1em]")
                  .attr("href", launcherAt(h.props.name))
                  .children(PlayIcon(h), h.span("Play on this computer")),
                h.p
                  .class(small, "text-ink-2")
                  .children(`PISCO ${version} runs here: it installs ${h.props.title} if it needs to, then starts it.`),
                h.p
                  .class(small, "text-ink-2")
                  .children(
                    h.a.attr("href", piscoLink(h.props.name)).children("Open in PISCO Play, if it is installed"),
                  ),
              ),
        }),
      ),
});
