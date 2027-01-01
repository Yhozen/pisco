// SPDX-License-Identifier: GPL-2.0-or-later
// The release of pisco a person installs, and what it can do.
import { Schema } from "effect";
import type { CatalogueApp } from "../catalogue/app.ts";

// `bytes`: the larger archive of each system's two (Intel and ARM); Windows has one, and none before 0.6.0.
export const Release = Schema.Struct({
  version: Schema.String,
  bytes: Schema.Struct({ mac: Schema.Number, linux: Schema.Number, windows: Schema.NullOr(Schema.Number) }),
});

export type Release = typeof Release.Type;

// GitHub's "latest": a person who copies the line next month gets that month's pisco, whichever release the page was
// made with. A picture's or a video's release is never the latest (tools/changelog.mjs publishes them so).
export const installLine = "curl -fsSL https://github.com/Yhozen/pisco/releases/latest/download/install.sh | sh";

// The same for Windows, in PowerShell.
export const installLineWindows = "irm https://github.com/Yhozen/pisco/releases/latest/download/install.ps1 | iex";

const numbers = (version: string): ReadonlyArray<number> => version.split(".").map(Number);

export const newerFirst = (a: string, b: string): number => {
  const [left, right] = [numbers(a), numbers(b)];
  const at = left.findIndex((number, index) => number !== right[index]);

  return at === -1 ? 0 : (right[at] ?? 0) - (left[at] ?? 0);
};

// `pisco open` (an app on the screen) and `pisco serve` (what a page can find) are not in 0.2.0.
export const opens = (from: Release | null): boolean => from === null || newerFirst(from.version, "0.3.0") <= 0;

// The line that starts an installed app. A release without `pisco open` runs what it prints, and shows no picture.
export const startLine = (from: Release | null, app: CatalogueApp): string | null => {
  if (opens(from)) {
    return `pisco open ${app.name}`;
  }

  return app.needs_gpu ? null : `pisco run ${app.name}`;
};
