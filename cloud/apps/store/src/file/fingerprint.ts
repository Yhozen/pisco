// SPDX-License-Identifier: GPL-2.0-or-later
// A file's fingerprint (its SHA-256), read piece by piece, so a file of gigabytes is never held whole. It runs in a
// worker (worker.ts): hashing on the page's own thread would stop it from answering.
import { Schema } from "effect";
import { UiSchema } from "effect/ui";
import { Sha256 } from "../../../../../web/sha256.mjs";

export const Reading = UiSchema.TaggedEnum({
  // How much of it is read, in whole hundredths.
  Read: { percent: Schema.Number },
  Done: { hex: Schema.String },
  // A folder, or a file that changed or went away after it was chosen.
  Failed: {},
});

export type Reading = typeof Reading.Type;

export const read = async (file: Blob, say: (reading: Reading) => void): Promise<void> => {
  const hash = new Sha256();
  let bytes = 0;
  let said = 0;

  try {
    for await (const piece of file.stream()) {
      hash.update(piece);
      bytes += piece.length;
      const percent = Math.floor((bytes / file.size) * 100);

      // A hundred messages at most, whatever the size.
      if (percent > said) {
        said = percent;
        say(Reading.Read({ percent }));
      }
    }

    say(Reading.Done({ hex: hash.hex() }));
  } catch {
    say(Reading.Failed());
  }
};
