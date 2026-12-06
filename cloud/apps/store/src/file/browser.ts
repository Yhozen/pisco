// SPDX-License-Identifier: GPL-2.0-or-later
// What the file check asks of the browser: the files dropped anywhere on the page, and the worker that reads one.
import { Effect, Option, Queue, Schema, Stream } from "effect";
import { Command, Mount, UiSchema } from "effect/ui";
import { Reading } from "./fingerprint.ts";

export const PersonsFile = Schema.instanceOf(File);

export const Drag = UiSchema.TaggedEnum({
  Entered: {},
  Left: {},
  Dropped: { files: Schema.Array(PersonsFile) },
});

type Drag = typeof Drag.Type;

const hasFiles = (event: DragEvent): boolean => event.dataTransfer?.types.includes("Files") === true;

// The kit's FileDrop takes what falls on its element. Here the whole window does, the bar and the foot included: a
// file dropped beside the mark would otherwise open in the tab, in place of the page.
export const FollowDrag = Mount.makeStream("FollowDrag", {}, (_: HTMLElement) =>
  Stream.callback<Drag>((queue) =>
    Effect.acquireRelease(
      Effect.sync(() => {
        const listening = new AbortController();
        const { signal } = listening;
        let over = false;

        const leave = () => {
          over = false;
          Queue.offerUnsafe(queue, Drag.Left());
        };

        // The browser takes a drop only if each dragover is refused at once, so these are plain listeners.
        window.addEventListener(
          "dragover",
          (event) => {
            if (!hasFiles(event)) {
              return;
            }

            event.preventDefault();

            if (event.dataTransfer !== null) {
              event.dataTransfer.dropEffect = "copy";
            }

            if (!over) {
              over = true;
              Queue.offerUnsafe(queue, Drag.Entered());
            }
          },
          { signal },
        );

        // From one element to another the drag is still over the page; out of the window there is no other element.
        window.addEventListener("dragleave", (event) => event.relatedTarget === null && over && leave(), { signal });

        window.addEventListener(
          "drop",
          (event) => {
            if (!hasFiles(event)) {
              return;
            }

            event.preventDefault();
            over = false;
            Queue.offerUnsafe(queue, Drag.Dropped({ files: [...(event.dataTransfer?.files ?? [])] }));
          },
          { signal },
        );

        return listening;
      }),
      (listening) => Effect.sync(() => listening.abort()),
    ),
  ),
);

const decodeReading = Schema.decodeUnknownOption(Reading);

// Another file, or leaving the page, stops the one being read: its worker ends with the Command.
export const ReadFile = Command.make(
  "ReadFile",
  { args: { file: PersonsFile }, stream: true, mode: "switch" },
  ({ file }) =>
    Stream.callback<Reading>((queue) =>
      Effect.acquireRelease(
        Effect.sync(() => {
          const worker = new Worker(new URL("./worker.ts", import.meta.url), { type: "module" });

          worker.addEventListener("message", (event) => {
            const reading = Option.getOrElse(decodeReading(event.data), () => Reading.Failed());
            Queue.offerUnsafe(queue, reading);

            if (!Reading.is("Read")(reading)) {
              Queue.endUnsafe(queue);
            }
          });

          worker.addEventListener("error", () => {
            Queue.offerUnsafe(queue, Reading.Failed());
            Queue.endUnsafe(queue);
          });

          worker.postMessage(file);

          return worker;
        }),
        (worker) => Effect.sync(() => worker.terminate()),
      ),
    ),
);
