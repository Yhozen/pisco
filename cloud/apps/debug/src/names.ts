// SPDX-License-Identifier: GPL-2.0-or-later
// The names of a debug run's files (cloud/README.md, "Debug runs"): in an address and in the bucket.
import { Schema } from "effect";

/** What a tester is called, in the bucket and in the list of testers. */
export const Label = Schema.String.pipe(
  Schema.check(Schema.isPattern(/^[a-z0-9][a-z0-9-]{0,31}$/, { message: 'small letters, digits and "-", 32 at most' })),
);

/** When a run began, UTC, and some chance: `20261230-141502-a1b2c3`. */
export const RunName = Schema.String.pipe(
  Schema.check(
    Schema.isPattern(/^\d{8}-\d{6}-[a-z0-9]{4,16}$/, { message: "a run's name, as 20261230-141502-a1b2c3" }),
  ),
);

export interface Place {
  readonly run: string;
  readonly kind: "samples" | "files";
  readonly name: string;
}

const isLabel = Schema.is(Label);
const isRunName = Schema.is(RunName);

const fileNames = {
  samples: /^\d{6}\.json\.gz$/,
  files: /^[a-z0-9][a-z0-9-]{0,63}(\.[a-z0-9]{1,8}){1,2}$/,
};

/** The file a run ends with. A run without it was cut short, or is still going. */
export const lastFile = "end.json";

const placeFrom = ([run, kind, name, ...more]: ReadonlyArray<string>): Place | null => {
  if (more.length > 0 || run === undefined || name === undefined || (kind !== "samples" && kind !== "files")) {
    return null;
  }

  return isRunName(run) && fileNames[kind].test(name) ? { run, kind, name } : null;
};

/** What `/runs/<run>/samples/<number>.json.gz` or `/runs/<run>/files/<name>` names; null for any other address. */
export const placeOf = (pathname: string): Place | null =>
  pathname.startsWith("/runs/") ? placeFrom(pathname.slice("/runs/".length).split("/")) : null;

/** The day a run began: the first eight digits of its name. Runs are listed by it. */
export const dayOf = (run: string): string => run.slice(0, 8);

export const keyOf = (label: string, { run, kind, name }: Place): string =>
  `runs/${dayOf(run)}/${label}/${run}/${kind}/${name}`;

/** keyOf, read back. Null for a key it would not have made, so that a name from the bucket is safe as a file's. */
export const placeOfKey = (key: string): (Place & { readonly label: string }) | null => {
  const [root, day, label, ...rest] = key.split("/");
  const place = placeFrom(rest);

  if (root !== "runs" || place === null || label === undefined || !isLabel(label)) {
    return null;
  }

  return day === dayOf(place.run) ? { ...place, label } : null;
};
