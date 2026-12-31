// SPDX-License-Identifier: GPL-2.0-or-later
// A button that copies a text, or a page's address, and says whether it did.
import { Effect, Schema } from "effect";
import { Command, Component, UiSchema } from "effect/ui";
import { Html } from "effect/ui/html";
import { CopyIcon, ShareIcon } from "./icons.ts";
import { button } from "../ui/style.ts";

// A page is made before its site is known, so an address is completed at the click.
export const Copied = UiSchema.TaggedEnum({ Text: { text: Schema.String }, Address: { path: Schema.String } });

export const CopyButtonMessage = UiSchema.TaggedEnum({
  ClickedCopy: {},
  SucceededCopy: {},
  FailedCopy: {},
  ElapsedNotice: {},
});

export class CopyToClipboard extends Command.Service<CopyToClipboard>()("store/CopyToClipboard", {
  args: { what: Copied },
  success: CopyButtonMessage,
}) {
  static readonly layer = this.toLayer(({ what }) =>
    Effect.tryPromise(() =>
      navigator.clipboard.writeText(
        Copied.match(what, {
          Text: ({ text }) => text,
          Address: ({ path }) => new URL(path, location.origin).href,
        }),
      ),
    ).pipe(
      Effect.match({
        onSuccess: () => CopyButtonMessage.SucceededCopy(),
        onFailure: () => CopyButtonMessage.FailedCopy(),
      }),
    ),
  );
}

export const WaitNotice = Command.make("WaitNotice", {}, () =>
  Effect.as(Effect.sleep("2600 millis"), CopyButtonMessage.ElapsedNotice()),
);

export const CopyButtonNoDeps = Html.component({
  name: "CopyButton",
  props: Schema.Struct({
    label: Schema.String,
    what: Copied,
    // In a command line, small beside the line
    size: Schema.optional(Schema.Literals(["md", "sm"])),
  }),
  model: Schema.Struct({ notice: Schema.Literals(["none", "copied", "failed"]) }),
  message: CopyButtonMessage,
}).make({
  init: () => ({ notice: "none" as const }),
  update: {
    ClickedCopy: ($) => $.run(CopyToClipboard.make({ what: $.props.what })),
    SucceededCopy: ($) => $.evolve({ notice: "copied" }).run(WaitNotice.make()),
    FailedCopy: ($) => $.evolve({ notice: "failed" }).run(WaitNotice.make()),
    ElapsedNotice: ($) => $.evolve({ notice: "none" }),
  },
  view: (h, { notice }) => {
    const words = { none: h.props.label, copied: "Copied", failed: "Could not copy" };

    return h.button
      .class(button("default", h.props.size ?? "md"), "font-sans")
      .attr("type", "button")
      .on("click", CopyButtonMessage.ClickedCopy())
      .children(
        Copied.match(h.props.what, { Text: () => CopyIcon(h), Address: () => ShareIcon(h) }),
        h.span.attr("aria-live", "polite").children(words[notice]),
      );
  },
});

export const CopyButton = CopyButtonNoDeps.pipe(Component.provide(CopyToClipboard.layer));

// Command: one line for a terminal (or for the console of Steam, which has no prompt), and its button.
export const CommandLine = <M>(h: Html.H<M>, line: string, at: "terminal" | "steam" = "terminal") =>
  h.div
    .key(line)
    .class(
      "flex max-w-full min-w-0 items-center gap-2 rounded-sm border border-rule bg-surface py-[0.35rem] pr-[0.35rem] pl-[0.85rem] font-mono text-sm leading-[1.4]",
    )
    .children(
      h.code
        .class(
          "flex-1 overflow-x-auto whitespace-nowrap [scrollbar-width:none]",
          at === "terminal" && "before:text-muted before:content-['$_']",
        )
        .attr("tabindex", "0")
        .children(line),
      CopyButton(h, { key: line, props: { label: "Copy", what: Copied.Text({ text: line }), size: "sm" } }),
    );
