// SPDX-License-Identifier: GPL-2.0-or-later
// Where a build in this tab starts (S6): an app's page offers it, /check keeps the right file first and goes there,
// an app built here is played from here, and nothing is offered where PISCO is on the computer.
import { describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { Router } from "effect/ui";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { Locator } from "effect/ui/testing";
import { InTabMessage, InTabNoDeps, KeepDropped, ReadInTab } from "../src/local/InTab.ts";
import { builder } from "./fixture.ts";

const right = "ab".repeat(32);

const open = (file: File | null) =>
  Effect.map(HtmlScene.make(InTabNoDeps, { app: "paint", file: file === null ? null : { file, sha256: right } }), (s) =>
    s.loaded("builder", builder).expectMount(ReadInTab({ app: "paint", version: "0.3.0" })),
  );

const read = (o: { pisco?: boolean; phone?: boolean; supported?: boolean; building?: boolean; play?: string | null }) =>
  InTabMessage.ReadInTab({
    pisco: o.pisco ?? false,
    phone: o.phone ?? false,
    supported: o.supported ?? true,
    building: o.building ?? false,
    play: o.play ?? null,
  });

describe("a build in this tab, where it starts", () => {
  it.effect("an app's page: Try building it in this tab (experiment), to the build's page", () =>
    Effect.gen(function* () {
      const s = yield* open(null);
      s.mounted(ReadInTab, read({}))
        .expect(HtmlLocator.role("link", { name: "Try building it in this tab (experiment)" }))
        .toHaveAttribute("href", "/build?app=paint&where=web")
        .expect(
          Locator.text("Nothing to install: this browser builds it and keeps it. The tab stays open while it builds."),
        )
        .toExist();
    }),
  );

  it.effect("/check: the file is kept in this browser first, then its build's page is opened", () =>
    Effect.gen(function* () {
      const file = new File(["MZ"], "Paint.exe");
      const s = yield* open(file);
      s.mounted(ReadInTab, read({}))
        .click(HtmlLocator.role("button", { name: "Build it in this tab (experiment)" }))
        .expectExact(KeepDropped.make({ file, sha256: right }))
        .expect(HtmlLocator.role("status"))
        .toHaveText("Keeping your file in this browser…")
        .resolve(KeepDropped, InTabMessage.KeptInput())
        .expectExact(Router.Push)
        .resolve(Router.Push, "navigated");
    }),
  );

  it.effect("a file that could not be kept: said", () =>
    Effect.gen(function* () {
      const s = yield* open(new File(["MZ"], "Paint.exe"));
      s.mounted(ReadInTab, read({}))
        .click(HtmlLocator.role("button", { name: "Build it in this tab (experiment)" }))
        .resolve(KeepDropped, InTabMessage.FailedKeep({ message: "The file could not be kept in this browser" }))
        .expect(HtmlLocator.role("alert"))
        .toHaveText("The file could not be kept in this browser");
    }),
  );

  it.effect("a browser that cannot build: the build's page says so, so /check links there with the file named", () =>
    Effect.gen(function* () {
      const s = yield* open(new File(["MZ"], "Paint.exe"));
      s.mounted(ReadInTab, read({ supported: false }))
        .expect(HtmlLocator.role("link", { name: "Build it in this tab (experiment)" }))
        .toHaveAttribute("href", `/build?app=paint&where=web&input=${right}`);
    }),
  );

  it.effect("built in this browser already: Play (built in this browser)", () =>
    Effect.gen(function* () {
      const s = yield* open(null);
      s.mounted(ReadInTab, read({ play: "/play/0.3.0/?app=paint&from=opfs" }))
        .expect(HtmlLocator.role("link", { name: "Play (built in this browser)" }))
        .toHaveAttribute("href", "/play/0.3.0/?app=paint&from=opfs")
        .expect(HtmlLocator.role("link", { name: "Try building it in this tab (experiment)" }))
        .toBeAbsent();
    }),
  );

  it.effect("this tab builds it already: the page offers to follow that build, and nothing else", () =>
    Effect.gen(function* () {
      const s = yield* open(null);
      s.mounted(ReadInTab, read({ building: true }))
        .expect(HtmlLocator.role("link", { name: "Building in this tab: follow it" }))
        .toHaveAttribute("href", "/build?app=paint&where=web")
        .expect(HtmlLocator.role("link"))
        .toHaveCount(1);
    }),
  );

  it.effect("a phone: nothing is offered (building in a tab is not for phones)", () =>
    Effect.gen(function* () {
      const s = yield* open(null);
      s.mounted(ReadInTab, read({ phone: true }))
        .expect(HtmlLocator.role("link"))
        .toHaveCount(0);
    }),
  );

  it.effect("PISCO on this computer: nothing is offered", () =>
    Effect.gen(function* () {
      const s = yield* open(null);
      s.mounted(ReadInTab, read({ pisco: true }))
        .expect(HtmlLocator.role("link"))
        .toHaveCount(0)
        .expect(HtmlLocator.role("button"))
        .toHaveCount(0);
    }),
  );

  it.effect("a site that publishes no builder: nothing, and nothing is asked", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(InTabNoDeps, { app: "paint", file: null });
      s.loaded("builder", null).expect(HtmlLocator.role("link")).toHaveCount(0);
    }),
  );
});
