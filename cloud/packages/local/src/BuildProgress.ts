// SPDX-License-Identifier: GPL-2.0-or-later
// BuildProgress: an install's steps, as docs/design/store/build.html draws them (BuildStep, its mark, its time and a bar
// for the long ones). Every number on it is one the install said.
import type { Html } from "effect/ui/html";
import type { BuildStep, BuildSteps } from "./BuildSteps.ts";
import { current } from "./BuildSteps.ts";

export const seconds = (s: number): string =>
  s < 60
    ? `${s.toFixed(s < 10 ? 1 : 0)} s`
    : `${Math.floor(s / 60)} min ${String(Math.round(s % 60)).padStart(2, "0")} s`;

const megabytes = (bytes: number): string => `${(bytes / 1e6).toFixed(bytes < 1e7 ? 1 : 0)} MB`;

// The mark's tick: the mock's, drawn in white over the step's colour, seen once the step is done.
const Tick = <M>(h: Html.H<M>) =>
  h.svg
    .class(
      "size-[0.7rem] text-white opacity-0 transition-opacity duration-(--t-fast) group-data-[state=done]/step:opacity-100",
    )
    .attrs({
      viewBox: "0 0 24 24",
      fill: "none",
      stroke: "currentColor",
      "stroke-width": "3",
      "stroke-linecap": "round",
      "aria-hidden": "true",
    })
    .children(h.path.attr("d", "m5 12.5 4.5 4.5L19 7.5"));

// The mock's states: a step still to come is "next"; one done before is drawn as done.
const drawn: Record<BuildStep["state"], string> = {
  waiting: "next",
  now: "now",
  done: "done",
  cached: "done",
  failed: "failed",
};

const stateWords: Record<BuildStep["state"], string> = {
  waiting: "waiting",
  now: "now",
  done: "done",
  cached: "already done",
  failed: "failed",
};

// The bar of a step that says how far it is: pieces, or bytes of a known size.
const Bar = <M>(h: Html.H<M>, step: BuildStep) => {
  const pieces = step.of !== null && step.of > 0 ? { at: step.done ?? 0, of: step.of } : null;

  const bytes =
    step.bytes !== null && step.total !== null && step.total > 0 ? { at: step.bytes, of: step.total } : null;

  const shown = pieces ?? bytes;

  if (step.state !== "now" || shown === null) {
    return null;
  }

  const words =
    pieces === null
      ? `${megabytes(shown.at)} of ${megabytes(shown.of)}`
      : `${pieces.at} of ${pieces.of} ${step.id === "compile" ? "pieces" : "parts"}`;

  return h.div
    .class("mt-2 grid max-w-md gap-2")
    .attrs({
      "data-progressing": "",
      role: "progressbar",
      "aria-label": step.text,
      "aria-valuemin": "0",
      "aria-valuemax": `${shown.of}`,
      "aria-valuenow": `${shown.at}`,
      "aria-valuetext": words,
    })
    .children(
      h.div.class("flex justify-between gap-3 text-sm").children(h.span(words)),
      h.div
        .class("relative h-1 overflow-hidden rounded-[2px] bg-[color-mix(in_oklab,currentColor_15%,transparent)]")
        .children(
          h.div
            .class("absolute inset-y-0 left-0 rounded-[inherit] bg-power transition-[width] duration-300 ease-linear")
            .attr("style", `width:${Math.min(100, (shown.at / shown.of) * 100).toFixed(1)}%`),
        ),
    );
};

const time = (step: BuildStep, t: number): string => {
  if (step.state === "done" || step.state === "failed") {
    return step.seconds === null ? "" : seconds(step.seconds);
  }

  if (step.state === "cached") {
    return "kept";
  }

  if (step.state === "now") {
    return step.bytes !== null && step.of === null
      ? megabytes(step.bytes)
      : seconds(Math.max(0, t - (step.began ?? t)));
  }

  return "";
};

// A step's row: its mark says its state (data-state, read by the classes of the parts inside it as group/step).
const ROW =
  "group/step grid grid-cols-[1.5rem_1fr_auto] items-start gap-3 border-b border-rule py-3 text-muted data-[state=now]:text-ink-2";

// A ring; full when done or failed; spinning while it runs (a ring with a gap, still, with reduced motion).
const MARK =
  "mt-[0.15rem] grid size-[1.1rem] place-items-center rounded-full border-[1.5px] border-rule-strong transition-colors duration-(--t-fast) group-data-[state=done]/step:border-level-plays group-data-[state=done]/step:bg-level-plays group-data-[state=done]/step:motion-safe:animate-pop group-data-[state=failed]/step:border-danger group-data-[state=failed]/step:bg-danger group-data-[state=now]/step:border-power group-data-[state=now]/step:motion-safe:animate-spin-mark group-data-[state=now]/step:motion-safe:border-t-transparent";

export const BuildStepRow = <M>(h: Html.H<M>, step: BuildStep, t: number) =>
  h.li
    .key(step.id)
    .class(ROW)
    .attr("data-state", drawn[step.state])
    .attr("aria-current", step.state === "now" ? "step" : undefined)
    .children(
      h.span.class(MARK).children(Tick(h)),
      h.div(
        h.div
          .class("font-medium text-ink-2 group-data-[state=now]/step:text-ink")
          .children(step.text, h.span.class("sr-only").children(`: ${stateWords[step.state]}`)),
        step.about !== null &&
          h.div
            .class("mt-[0.15rem] max-w-[36em] font-mono text-sm/[1.55] tracking-normal tabular-nums wrap-anywhere")
            .children(step.about),
        Bar(h, step),
      ),
      h.span.class("font-mono text-sm leading-normal tracking-normal tabular-nums").children(time(step, t)),
    );

// What the head and the list say where a build is not an install (a build in a tab of the browser).
export interface ProgressWords {
  readonly done: string;
  readonly list: string;
  // The head that says where it is and how long so far; none before a build starts.
  readonly head?: boolean;
}

// The whole of it: where it is, how long so far, and each step.
export const BuildProgress = <M>(
  h: Html.H<M>,
  build: BuildSteps,
  title: string,
  words: ProgressWords = { done: `${title} is installed.`, list: `Installing ${title}` },
) => {
  const now = current(build);
  const failed = build.steps.find((s) => s.state === "failed") ?? null;

  const head = (() => {
    if (build.installed) {
      return words.done;
    }

    if (build.state === "cancelled") {
      return "Stopped. What was done is kept.";
    }

    if (failed !== null || build.error !== null) {
      return failed === null ? "It stopped." : `It stopped while ${failed.text.toLowerCase()}.`;
    }

    return now === null ? "Waiting…" : `${now.text}…`;
  })();

  return h.div.class("grid gap-6").children(
    words.head !== false &&
      h.div
        .class("grid gap-2 rounded-lg border border-rule bg-surface p-4")
        .attr("role", "status")
        .children(
          h.div
            .class("flex flex-wrap items-baseline justify-between gap-3")
            .children(
              h.b.class("text-lg leading-[1.2] font-semibold tracking-normal").children(head),
              h.span.class("font-mono text-sm tracking-normal text-muted tabular-nums").children(seconds(build.t)),
            ),
        ),
    h.ol
      .class("grid border-t border-rule")
      .attrs({ role: "list", "aria-label": words.list })
      .children(build.steps.map((s) => BuildStepRow(h, s, build.t))),
    build.error !== null &&
      h.p
        .class(
          "rounded-md border border-[color-mix(in_oklab,var(--color-danger)_40%,var(--color-rule))] px-4 py-3 text-sm whitespace-pre-wrap",
        )
        .attr("role", "alert")
        .children(build.error),
  );
};
