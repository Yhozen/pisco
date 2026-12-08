// SPDX-License-Identifier: GPL-2.0-or-later
import { describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import {
  Copied,
  CopyButtonMessage,
  CopyButtonNoDeps,
  CopyToClipboard,
  WaitNotice,
} from "../src/components/CopyButton.ts";

const button = HtmlLocator.role("button");
const props = { label: "Copy", what: Copied.Text({ text: "pisco install doom" }) };

describe("CopyButton", () => {
  it.effect("copies its line, says so, and goes back to its label", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(CopyButtonNoDeps, props);
      s.click(button)
        .expectExact(CopyToClipboard.make({ what: props.what }))
        .resolve(CopyToClipboard, CopyButtonMessage.SucceededCopy())
        .expect(button)
        .toHaveText("Copied")
        .resolve(WaitNotice, CopyButtonMessage.ElapsedNotice())
        .expect(button)
        .toHaveText("Copy");
    }),
  );

  it.effect("a browser that refuses is not called a success", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(CopyButtonNoDeps, props);
      s.click(button)
        .resolve(CopyToClipboard, CopyButtonMessage.FailedCopy())
        .expect(button)
        .toHaveText("Could not copy")
        .resolve(WaitNotice, CopyButtonMessage.ElapsedNotice());
    }),
  );
});
