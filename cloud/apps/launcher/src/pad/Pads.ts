// SPDX-License-Identifier: GPL-2.0-or-later
// The gamepads, read each frame, and the focus they move. Only the first pad with the standard mapping is read.
import { Context, Effect, Layer, Queue, Stream } from "effect";
import { Command, Subscription } from "effect/ui";
import type { PadAction, PadSnapshot } from "./pad.ts";
import { Direction, padActions, released } from "./pad.ts";

export class Pads extends Context.Service<Pads, { readonly snapshots: Stream.Stream<PadSnapshot> }>()(
  "launcher/pad/Pads",
) {
  // Each animation frame, what the pad holds (or nothing held, with no pad).
  static readonly layerBrowser = Layer.succeed(
    Pads,
    Pads.of({
      snapshots: Stream.callback<PadSnapshot>((queue) =>
        Effect.acquireRelease(
          Effect.sync(() => {
            let frame = 0;

            const read = () => {
              const pad = [...navigator.getGamepads()].find((p) => p !== null && p.mapping === "standard") ?? null;

              Queue.offerUnsafe(
                queue,
                pad === null ? released : { buttons: pad.buttons.map((b) => b.pressed), axes: [...pad.axes] },
              );

              frame = requestAnimationFrame(read);
            };

            frame = requestAnimationFrame(read);

            return () => cancelAnimationFrame(frame);
          }),
          (stop) => Effect.sync(stop),
        ),
      ),
    }),
  );

  // No pad: a page in a test, or a host with none.
  static readonly layerNone = Layer.succeed(Pads, Pads.of({ snapshots: Stream.never }));
}

// The actions of the pad, as a page's messages, while the page listens.
export const padSubscription = <Msg>(toMessage: (action: PadAction) => Msg) =>
  Subscription.make(
    "pad",
    Stream.unwrap(
      Effect.map(Pads, ({ snapshots }) =>
        snapshots.pipe(
          Stream.mapAccum(
            () => released,
            (before, now) => [now, padActions(before, now)] as const,
          ),
          Stream.map(toMessage),
        ),
      ),
    ),
  );

const middle = (element: HTMLElement) => {
  const box = element.getBoundingClientRect();

  return { x: box.left + box.width / 2, y: box.top + box.height / 2 };
};

const ways: Record<Direction, readonly [number, number]> = { up: [0, -1], down: [0, 1], left: [-1, 0], right: [1, 0] };

// The element that would be met going that way from the focused one: the nearest whose middle lies that way, the
// sideways distance counted twice. With nothing focused, the first.
const nearest = (direction: Direction) => {
  const all = [
    ...document.querySelectorAll<HTMLElement>(
      "a[href], button:not([disabled]), input:not([disabled]), [tabindex]:not([tabindex='-1'])",
    ),
  ].filter((element) => element.offsetParent !== null && element.closest("[inert]") === null);

  const from = all.find((element) => element.matches(":focus")) ?? null;

  if (from === null) {
    return all[0] ?? null;
  }

  const at = middle(from);
  const [ax, ay] = ways[direction];

  const scored = all
    .flatMap((element) => {
      const to = middle(element);
      const along = (to.x - at.x) * ax + (to.y - at.y) * ay;
      const across = Math.abs((to.x - at.x) * ay) + Math.abs((to.y - at.y) * ax);

      return element === from || along <= 1 ? [] : [{ element, score: along + across * 2 }];
    })
    .toSorted((a, b) => a.score - b.score);

  return scored[0]?.element ?? null;
};

export const MoveFocus = Command.make("MoveFocus", { args: { direction: Direction } }, ({ direction }) =>
  Effect.sync(() => {
    const to = nearest(direction);

    to?.focus();
    to?.scrollIntoView({ block: "nearest", inline: "nearest" });
  }),
);

// A press of A is a click of what has the focus.
export const PressFocused = Command.make("PressFocused", {}, () =>
  Effect.sync(() => {
    document.querySelector<HTMLElement>(":focus")?.click();
  }),
);

// What A and the d-pad do on any page: press, or move the focus. B, Y and the menu are the page's own.
export const moveOrPress = (action: Direction | "press") =>
  action === "press"
    ? PressFocused.make().pipe(Command.asNoop)
    : MoveFocus.make({ direction: action }).pipe(Command.asNoop);
