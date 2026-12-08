// SPDX-License-Identifier: GPL-2.0-or-later
// What the Player asks of the browser: the frame's messages both ways, and full screen.
import { Effect, Option, Stream } from "effect";
import { Command, Mount, Renderer } from "effect/ui";
import { Html } from "effect/ui/html";
import { decodePlayerSays, PlayerTakes } from "./messages.ts";

// Chrome and Edge give a page the short Esc in full screen when it asks; a frame cannot ask, so the page around does.
// TypeScript's DOM library does not have it.
declare global {
  interface Navigator {
    readonly keyboard?: {
      readonly lock: (keys: ReadonlyArray<string>) => Promise<void>;
      readonly unlock: () => void;
    };
  }
}

export const Frame = Html.ref("Frame", "iframe");

export const Screen = Html.ref("Screen", "div");

// Follows the player in this frame: only its own window's messages, of this origin, of the version we speak.
export const FollowPlayer = Mount.makeStream("FollowPlayer", {}, (frame: HTMLIFrameElement) =>
  Stream.fromEventListener<MessageEvent>(window, "message").pipe(
    Stream.filter((event) => event.source === frame.contentWindow && event.origin === location.origin),
    Stream.flatMap((event) =>
      Option.match(decodePlayerSays(event.data), { onNone: () => Stream.empty, onSome: Stream.succeed }),
    ),
  ),
);

export const TellPlayer = Command.make("TellPlayer", { args: { message: PlayerTakes } }, ({ message }) =>
  Renderer.Refs.use((refs) => refs.lookup(Frame)).pipe(
    Effect.map(Option.map((frame) => frame.contentWindow?.postMessage({ player: 1, ...message }, location.origin))),
    Effect.asVoid,
  ),
);

export const EnterFullScreen = Command.make("EnterFullScreen", {}, () =>
  Renderer.Refs.use((refs) => refs.lookup(Screen)).pipe(
    Effect.flatMap((screen) =>
      Effect.tryPromise(async () => {
        await Option.getOrThrow(screen).requestFullscreen();
        await navigator.keyboard?.lock(["Escape"]).catch(() => undefined);
      }),
    ),
    Effect.match({ onSuccess: () => ({ entered: true }), onFailure: () => ({ entered: false }) }),
  ),
);

// Whether this screen is the one shown in full, each time that changes.
export const FollowFullScreen = Mount.makeStream("FollowFullScreen", {}, (screen: HTMLElement) =>
  Stream.fromEventListener(screen.ownerDocument, "fullscreenchange").pipe(
    Stream.map(() => {
      const full = screen.ownerDocument.fullscreenElement === screen;

      if (!full) {
        navigator.keyboard?.unlock();
      }

      return full;
    }),
  ),
);
