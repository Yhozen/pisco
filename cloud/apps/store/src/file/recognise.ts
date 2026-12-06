// SPDX-License-Identifier: GPL-2.0-or-later
// Which app of the catalogue a file is for.
import type { CatalogueApp, Input } from "../catalogue/app.ts";
import { find } from "../catalogue/browse.ts";

export interface Known {
  readonly app: CatalogueApp;
  readonly input: Input;
  readonly sha256: ReadonlyArray<string>;
}

export interface Seen {
  readonly name: string;
  readonly hex: string;
}

export type Answer =
  | { readonly match: "yes"; readonly known: Known }
  | { readonly match: "near"; readonly known: Known }
  | { readonly match: "no" };

// The files a person can have that the catalogue names by fingerprint, in the order the catalogue's page has the apps.
export const knownFiles = (apps: ReadonlyArray<CatalogueApp>): ReadonlyArray<Known> =>
  find(apps, { q: "", kind: "all", type: "all", systems: [] }).groups.flatMap((group) =>
    group.apps.flatMap((app) =>
      app.inputs.flatMap((input) =>
        input.how === "built" || input.kind === "folder" || input.sha256 === null
          ? []
          : [{ app, input, sha256: input.sha256 }],
      ),
    ),
  );

// A browser that has the name already writes "Tag_setup (1).exe".
const plainName = (name: string): string => name.toLowerCase().replace(/ ?\(\d+\)(?=\.[^.]*$|$)/, "");

export const recognise = (known: ReadonlyArray<Known>, { hex, name }: Seen): Answer => {
  const same = known.find(({ sha256 }) => sha256.includes(hex));

  if (same !== undefined) {
    return { match: "yes", known: same };
  }

  const named = known.find(({ input }) => plainName(input.file) === plainName(name));

  return named === undefined ? { match: "no" } : { match: "near", known: named };
};
