// SPDX-License-Identifier: GPL-2.0-or-later
// A build followed (S5): a real install's events (hello32's, recorded), the steps as they came, Play at the end; Stop;
// and an address that names no build.
import { describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { readFileSync } from "node:fs";
import { Component } from "effect/ui";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { readEvents } from "@pisco-cloud/local/events";
import { BuildPageMessage, BuildPageNoDeps, FindPlay, FollowJob, SayNoJob, StopBuild } from "../src/pages/Build.ts";
import { maze } from "./fixture.ts";

const recorded = readEvents(
  readFileSync(new URL("../../../packages/local/test/fixtures/hello32-install.ndjson", import.meta.url), "utf8"),
);

const heard = BuildPageMessage.ReceivedEvent;

const open = (job: string | null) =>
  Effect.map(HtmlScene.make(BuildPageNoDeps, { job, app: "maze" }), (s) => s.loaded("app", maze));

describe("a build followed", () => {
  it.effect("its events as they come, from PISCO's job; done: Play, with the player's address PISCO gives", () =>
    Effect.gen(function* () {
      const s = yield* open("j1");

      for (const event of recorded.slice(0, 30)) {
        s.mounted(FollowJob, heard({ event }));
      }

      s.expect(HtmlLocator.role("list", { name: "Installing Maze" }))
        .toHaveText(/now/)
        .expect(HtmlLocator.role("button", { name: "Stop building" }))
        .toExist();

      for (const event of recorded.slice(30)) {
        s.mounted(FollowJob, heard({ event }));
      }

      s.mounted(FollowJob, heard({ event: { event: "job", id: "j1", app: "maze", state: "done" } }))
        .expectExact(FindPlay.make({ app: "maze" }))
        .resolve(FindPlay, BuildPageMessage.FoundPlay({ play: "/play/0.3.0/?app=maze" }))
        .expect(HtmlLocator.role("heading", { name: "Maze is ready." }))
        .toExist()
        .expect(HtmlLocator.role("link", { name: "Play" }))
        .toHaveAttribute("href", "/play/0.3.0/?app=maze");
    }),
  );

  it.effect("Stop asks PISCO once; the job's own events say it stopped", () =>
    Effect.gen(function* () {
      const s = yield* open("j1");
      s.mounted(FollowJob, heard({ event: { event: "job", id: "j1", app: "maze", state: "running" } }))
        .click(HtmlLocator.role("button", { name: "Stop building" }))
        .expectExact(StopBuild.make({ job: "j1" }))
        .resolve(StopBuild, Component.noop)
        .expect(HtmlLocator.role("button", { name: "Stopping…" }))
        .toBeDisabled(true)
        .mounted(FollowJob, heard({ event: { event: "job", id: "j1", app: "maze", state: "cancelled" } }))
        .expect(HtmlLocator.role("heading", { name: "Stopped." }))
        .toExist();
    }),
  );

  it.effect("no job in the address: it says so and follows nothing", () =>
    Effect.gen(function* () {
      const s = yield* open(null);
      // Empty until the browser has the address (the page made at build time serves ?where=web too); then it says so,
      // and nothing is mounted to follow.
      s.expect(HtmlLocator.role("alert"))
        .toHaveCount(0)
        .mounted(SayNoJob, BuildPageMessage.FoundNoJob())
        .expect(HtmlLocator.role("alert"))
        .toHaveText("This address names no build.");
    }),
  );
});
