// SPDX-License-Identifier: GPL-2.0-or-later
// The names of a debug run's files (cloud/README.md, "Debug runs"): in an address and in the bucket.
export type Place = {
  readonly run: string;
  readonly kind: "samples" | "files";
  readonly name: string;
};

const address = /^\/runs\/([^/]+)\/(samples|files)\/([^/]+)$/;
const runName = /^\d{8}-\d{6}-[a-z0-9]{4,16}$/;
const labelName = /^[a-z0-9][a-z0-9-]{0,31}$/;

const names = {
  samples: /^\d{6}\.json\.gz$/,
  files: /^[a-z0-9][a-z0-9-]{0,63}(\.[a-z0-9]{1,8}){1,2}$/,
};

/** The file a run ends with. A run without it was cut short, or is still going. */
export const lastFile = "end.json";

export const isRun = (run: string): boolean => runName.test(run);

export const isLabel = (label: string): boolean => labelName.test(label);

const checked = (run: string | undefined, kind: string | undefined, name: string | undefined): Place | null => {
  if (run === undefined || name === undefined || !isRun(run)) {
    return null;
  }

  if (kind !== "samples" && kind !== "files") {
    return null;
  }

  return names[kind].test(name) ? { run, kind, name } : null;
};

/** What `/runs/<run>/samples/<number>.json.gz` or `/runs/<run>/files/<name>` names; null for any other address. */
export const placeOf = (pathname: string): Place | null => {
  const [, run, kind, name] = address.exec(pathname) ?? [];

  return checked(run, kind, name);
};

/** The day a run began, UTC: the first eight digits of its name. Runs are listed by it. */
export const dayOf = (run: string): string => run.slice(0, 8);

export const keyOf = (label: string, { run, kind, name }: Place): string =>
  `runs/${dayOf(run)}/${label}/${run}/${kind}/${name}`;

/** keyOf, read back. Null for a key it would not have made, so that a name from the bucket is safe as a file's. */
export const placeOfKey = (key: string): (Place & { readonly label: string }) | null => {
  const [root, day, label, run, kind, name, ...rest] = key.split("/");
  const place = checked(run, kind, name);

  if (place === null || label === undefined || !isLabel(label)) {
    return null;
  }

  return root === "runs" && rest.length === 0 && day === dayOf(place.run) ? { ...place, label } : null;
};
