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

// The mark's tick: the mock's, drawn in white over the step's colour.
const Tick = <M>(h: Html.H<M>) =>
  h.svg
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
    .class("progress")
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
      h.div.class("progress__head").children(h.span.class("t-small").children(words)),
      h.div
        .class("progress__track")
        .children(
          h.div
            .class("progress__indicator")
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

export const BuildStepRow = <M>(h: Html.H<M>, step: BuildStep, t: number) =>
  h.li
    .key(step.id)
    .class("build-step")
    .attr("data-state", drawn[step.state])
    .attr("aria-current", step.state === "now" ? "step" : undefined)
    .children(
      h.span.class("build-step__mark").children(Tick(h)),
      h.div(
        h.div
          .class("build-step__name")
          .children(step.text, h.span.class("visually-hidden").children(`: ${stateWords[step.state]}`)),
        step.about !== null && h.div.class("build-step__what", "mono").children(step.about),
        Bar(h, step),
      ),
      h.span.class("build-step__time").children(time(step, t)),
    );

// The whole of it: where it is, how long so far, and each step.
export const BuildProgress = <M>(h: Html.H<M>, build: BuildSteps, title: string) => {
  const now = current(build);
  const failed = build.steps.find((s) => s.state === "failed") ?? null;

  const head = (() => {
    if (build.installed) {
      return `${title} is installed.`;
    }

    if (build.state === "cancelled") {
      return "Stopped. What was done is kept.";
    }

    if (failed !== null || build.error !== null) {
      return failed === null ? "It stopped." : `It stopped while ${failed.text.toLowerCase()}.`;
    }

    return now === null ? "Waiting…" : `${now.text}…`;
  })();

  return h.div.class("build").children(
    h.div
      .class("overall")
      .attr("role", "status")
      .children(
        h.div
          .class("overall__big")
          .children(h.b(head), h.span.class("num", "t-small", "muted").children(seconds(build.t))),
      ),
    h.ol
      .class("build-steps")
      .attrs({ role: "list", "aria-label": `Installing ${title}` })
      .children(build.steps.map((s) => BuildStepRow(h, s, build.t))),
    build.error !== null && h.p.class("build__error").attr("role", "alert").children(build.error),
  );
};
