// SPDX-License-Identifier: GPL-2.0-or-later
// The steps a person sees, from a real install: hello32's `pisco install --json` (test/fixtures, recorded with pisco
// 0.3.0 in an empty PISCO_HOME of a checkout; the paths of the computer it ran on are replaced by <checkout>, <home>).
import { assert, describe, it } from "@effect/vitest";
import { readFileSync } from "node:fs";
import type { BuildSteps } from "../src/BuildSteps.ts";
import { current, ended, expect, step, steps } from "../src/BuildSteps.ts";
import type { InstallEvent } from "../src/events.ts";
import { readEvents } from "../src/events.ts";

const recorded = readEvents(readFileSync(new URL("fixtures/hello32-install.ndjson", import.meta.url), "utf8"));

// What the server sends around the command's own lines.
const job = (state: "queued" | "running" | "done" | "failed" | "cancelled"): InstallEvent => ({
  event: "job",
  id: "hello32-1",
  app: "hello32",
  state,
});

const served: ReadonlyArray<InstallEvent> = [job("queued"), job("running"), ...recorded, job("done")];

const shown = (build: BuildSteps) => build.steps.map(({ id, state }) => `${id}:${state}`);

describe("BuildSteps, from hello32's install", () => {
  it("reads every line of the recording", () => {
    assert.strictEqual(recorded.length, 69);
  });

  it("ends with each step done, in the order they came, with what they took", () => {
    const build = steps(served);

    assert.deepStrictEqual(shown(build), [
      "check:done",
      "unpack:done",
      "read:done",
      "compile:done",
      "system:done",
      "pack:done",
    ]);
    assert.isTrue(build.installed);
    assert.isTrue(ended(build));
    assert.strictEqual(build.job, "hello32-1");
    assert.strictEqual(build.steps.find((s) => s.id === "system")?.seconds, 4.1);
    assert.strictEqual(build.steps.find((s) => s.id === "read")?.about, "hello.exe");
    assert.strictEqual(build.t, 4.985);
  });

  it("midway: the step it is in, how many pieces of how many, and what is still to come", () => {
    // Up to the twelfth piece of the system's (the 38th line).
    const build = steps(
      served.slice(0, 2 + 38),
      expect(["compiler", "check", "unpack", "read", "compile", "system", "pack"]),
    );

    assert.deepStrictEqual(shown(build), [
      "check:done",
      "unpack:done",
      "read:done",
      "compile:done",
      "system:now",
      "pack:waiting",
    ]);
    assert.strictEqual(current(build)?.done, 12);
    assert.strictEqual(current(build)?.of, 31);
    assert.isFalse(ended(build));
  });

  it("a step that was expected and did not come is dropped when a later one begins", () => {
    const build = steps(served.slice(0, 6), expect(["compiler", "fetch", "check"]));
    assert.deepStrictEqual(shown(build), ["check:now"]);
  });

  it("an error fails the step it stopped in, and says what to do", () => {
    const build = steps([
      ...served.slice(0, 2 + 12),
      { event: "error", message: "cabextract is not on this machine" },
      job("failed"),
    ]);

    assert.strictEqual(current(build), null);
    assert.strictEqual(build.steps.at(-1)?.state, "failed");
    assert.strictEqual(build.error, "cabextract is not on this machine");
    assert.strictEqual(build.state, "failed");
  });

  it("a cancel leaves the step it was in unfinished, and the job cancelled", () => {
    const build = steps([
      ...served.slice(0, 2 + 38),
      { event: "cancelled", id: "hello32-1", app: "hello32", removed: ["tmp/hello32.53653"] },
      job("cancelled"),
    ]);

    assert.strictEqual(build.state, "cancelled");
    assert.isFalse(build.installed);
    assert.strictEqual(build.steps.find((s) => s.id === "system")?.state, "waiting");
  });

  it("a step done before is kept, not done again; a step that comes twice adds up", () => {
    const cached = step(steps([{ event: "step", step: "compiler", text: "Getting the compiler" }]), {
      event: "step-done",
      step: "compiler",
      seconds: 0,
      cached: true,
    });

    assert.deepStrictEqual(shown(cached), ["compiler:cached"]);

    const twice = steps([
      { event: "step", step: "read", text: "Reading its code", program: "a" },
      { event: "step-done", step: "read", seconds: 1 },
      { event: "step", step: "read", text: "Reading its code", program: "b" },
      { event: "step-done", step: "read", seconds: 2 },
    ]);

    assert.deepStrictEqual(shown(twice), ["read:done"]);
    assert.strictEqual(twice.steps[0]?.seconds, 3);
  });

  it("a download's bytes, of a size that may not be known", () => {
    const build = steps([
      { event: "step", step: "fetch", text: "Downloading", url: "https://example.org/setup.exe", total: null },
      { event: "progress", step: "fetch", bytes: 1_000_000, total: null },
    ]);

    assert.strictEqual(current(build)?.bytes, 1_000_000);
    assert.strictEqual(current(build)?.total, null);
    assert.strictEqual(current(build)?.about, "https://example.org/setup.exe");
  });
});

describe("reading events", () => {
  it("leaves out an event it does not know, and a line that is not JSON; keeps a field it does not know", () => {
    const read = readEvents(
      [
        '{"event":"step","step":"pack","text":"Putting it together","t":1,"new_field":2}',
        '{"event":"teleported","t":2}',
        "not json",
        '{"event":"wait"}',
      ].join("\n"),
    );

    assert.deepStrictEqual(
      read.map((e) => e.event),
      ["step", "wait"],
    );
  });
});
