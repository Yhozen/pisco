// SPDX-License-Identifier: GPL-2.0-or-later
// The steps of an install as a person sees them, from its events (docs/spec/local.md#events): a pure fold, so a page
// that opens a job's events again draws the same steps.
import { Match, Schema } from "effect";
import type { InstallEvent } from "./events.ts";
import { JobState, StepId } from "./events.ts";

export const StepState = Schema.Literals(["waiting", "now", "done", "cached", "failed"]);

export type StepState = typeof StepState.Type;

export const BuildStep = Schema.Struct({
  id: StepId,
  // What a person reads: the event's own `text`.
  text: Schema.String,
  state: StepState,
  // What it is about: the program read, the address fetched from.
  about: Schema.NullOr(Schema.String),
  // Seconds it took, once it ended (a step that comes again adds up); the event's time it began, while it runs.
  seconds: Schema.NullOr(Schema.Number),
  began: Schema.NullOr(Schema.Number),
  // Pieces (`done` of `of`), or bytes of a download (`total` may be unknown).
  done: Schema.NullOr(Schema.Number),
  of: Schema.NullOr(Schema.Number),
  bytes: Schema.NullOr(Schema.Number),
  total: Schema.NullOr(Schema.Number),
});

export type BuildStep = typeof BuildStep.Type;

export const BuildSteps = Schema.Struct({
  steps: Schema.Array(BuildStep),
  job: Schema.NullOr(Schema.String),
  state: Schema.NullOr(JobState),
  // The last event's time, in seconds since the command started.
  t: Schema.Number,
  installed: Schema.Boolean,
  error: Schema.NullOr(Schema.String),
  // The last thing it said to a terminal.
  said: Schema.NullOr(Schema.String),
});

export type BuildSteps = typeof BuildSteps.Type;

// The words of the steps a person may see before they begin (docs/spec/local.md, the table of steps).
export const STEP_WORDS: ReadonlyMap<string, string> = new Map([
  ["compiler", "Getting the compiler"],
  ["tool", "Getting a tool the build needs"],
  ["fetch", "Downloading"],
  ["check", "Checking it is the right file"],
  ["unpack", "Unpacking the installer"],
  ["read", "Reading its code"],
  ["compile", "Compiling it"],
  ["system", "Adding the system it expects"],
  ["shaders", "Preparing its shaders"],
  ["pack", "Putting it together"],
]);

const row = (id: string, text: string, state: StepState): BuildStep => ({
  id,
  text,
  state,
  about: null,
  seconds: null,
  began: null,
  done: null,
  of: null,
  bytes: null,
  total: null,
});

// Before the first event: the steps it is expected to take, waiting. A step that does not come is dropped when a later
// one begins.
export const expect = (ids: ReadonlyArray<string>): BuildSteps => ({
  steps: ids.map((id) => row(id, STEP_WORDS.get(id) ?? id, "waiting")),
  job: null,
  state: null,
  t: 0,
  installed: false,
  error: null,
  said: null,
});

export const empty: BuildSteps = expect([]);

const isWaiting = (step: BuildStep) => step.state === "waiting";

const change = (steps: ReadonlyArray<BuildStep>, id: string, f: (step: BuildStep) => BuildStep) =>
  steps.map((step) => (step.id === id ? f(step) : step));

const begin = (steps: ReadonlyArray<BuildStep>, id: string, text: string, about: string | null, t: number) => {
  const at = steps.findIndex((step) => step.id === id);

  const started = (step: BuildStep): BuildStep => ({
    ...step,
    text,
    about,
    state: "now",
    began: t,
    done: null,
    of: null,
  });

  if (at === -1) {
    // Before the steps still waiting: they come after it.
    const firstWaiting = steps.findIndex(isWaiting);
    const before = firstWaiting === -1 ? steps : steps.slice(0, firstWaiting);
    const after = firstWaiting === -1 ? [] : steps.slice(firstWaiting);

    return [...before, started(row(id, text, "now")), ...after];
  }

  // The steps that were waiting before this one did not come.
  return steps.flatMap((step, i) => {
    if (i === at) {
      return [started(step)];
    }

    return i < at && isWaiting(step) ? [] : [step];
  });
};

const aboutOf = (event: { readonly program?: string; readonly url?: string | null; readonly input?: string }) =>
  event.program ?? event.url ?? event.input ?? null;

// The steps after one more event. An event that says nothing of the steps changes only the time.
export const step = (steps: BuildSteps, event: InstallEvent): BuildSteps => {
  const at = { ...steps, t: event.t ?? steps.t };

  return Match.value(event).pipe(
    Match.discriminatorsExhaustive("event")({
      start: () => at,
      step: (e) => ({ ...at, steps: begin(at.steps, e.step, e.text, aboutOf(e), at.t) }),
      progress: (e) => ({
        ...at,
        steps: change(at.steps, e.step, (s) => ({
          ...s,
          done: e.done ?? s.done,
          of: e.of ?? s.of,
          bytes: e.bytes ?? s.bytes,
          total: e.total === undefined ? s.total : e.total,
        })),
      }),
      "step-done": (e) => ({
        ...at,
        steps: change(at.steps, e.step, (s) => ({
          ...s,
          state: e.failed === true ? "failed" : e.cached === true && s.seconds === null ? "cached" : "done",
          seconds: (s.seconds ?? 0) + e.seconds,
          began: null,
        })),
      }),
      log: (e) => ({ ...at, said: e.text }),
      built: () => at,
      done: () => ({ ...at, installed: true }),
      // The step it stopped in failed.
      error: (e) => ({
        ...at,
        error: e.message,
        steps: at.steps.map((s) => (s.state === "now" ? { ...s, state: "failed" as const, began: null } : s)),
      }),
      job: (e) => ({ ...at, job: e.id, state: e.state }),
      // Stopped: the step it was in did not end.
      cancelled: (e) => ({
        ...at,
        job: e.id,
        state: "cancelled" as const,
        steps: at.steps.map((s) => (s.state === "now" ? { ...s, state: "waiting" as const, began: null } : s)),
      }),
      wait: () => steps,
    }),
  );
};

export const steps = (events: Iterable<InstallEvent>, from: BuildSteps = empty): BuildSteps =>
  Array.from(events).reduce(step, from);

// Whether the job has ended, and how.
export const ended = (steps: BuildSteps): boolean =>
  steps.state === "done" || steps.state === "failed" || steps.state === "cancelled";

export const current = (steps: BuildSteps): BuildStep | null => steps.steps.find((s) => s.state === "now") ?? null;
