// SPDX-License-Identifier: GPL-2.0-or-later
import { DateTime, Effect, FileSystem, Path } from "effect";
import { dayOf, isRun, lastFile, placeOfKey } from "../src/names.ts";
import { Runs, RunsError } from "./bucket.ts";
import type { Kept } from "./bucket.ts";

export interface Run {
  readonly run: string;
  readonly label: string;
  readonly samples: number;
  readonly files: number;
  readonly bytes: number;
  readonly seconds: number;
  readonly state: "ended" | "going" | "cut short";
}

// A sample comes every 10 seconds: after two minutes without one a run is not going any more.
const silence = 120_000;

/** The runs these objects are of, the newest first. A key that is no run's is left out. */
export const runsOf = (objects: ReadonlyArray<Kept>, now: DateTime.Utc): ReadonlyArray<Run> => {
  const runs = new Map<string, Run & { readonly first: number; readonly last: number }>();

  for (const { key, size, at } of objects) {
    const place = placeOfKey(key);

    if (place === null) {
      continue;
    }

    const id = `${place.label}/${place.run}`;
    const when = DateTime.toEpochMillis(at);
    const had = runs.get(id);
    const first = Math.min(had?.first ?? when, when);
    const last = Math.max(had?.last ?? when, when);
    const ended = had?.state === "ended" || (place.kind === "files" && place.name === lastFile);
    const going = DateTime.toEpochMillis(now) - last < silence;

    runs.set(id, {
      run: place.run,
      label: place.label,
      samples: (had?.samples ?? 0) + (place.kind === "samples" ? 1 : 0),
      files: (had?.files ?? 0) + (place.kind === "files" ? 1 : 0),
      bytes: (had?.bytes ?? 0) + size,
      seconds: Math.round((last - first) / 1000),
      state: ended ? "ended" : going ? "going" : "cut short",
      first,
      last,
    });
  }

  return Array.from(runs.values(), ({ first: _first, last: _last, ...run }) => run).sort((a, b) =>
    b.run.localeCompare(a.run),
  );
};

/** The runs that began in the last `days` days (UTC), today's among them. */
export const recentRuns = Effect.fn("recentRuns")(function* (days: number) {
  const runs = yield* Runs;
  const now = yield* DateTime.now;

  const prefixes = Array.from({ length: days }, (_, back) => {
    const day = DateTime.formatIsoDateUtc(DateTime.subtract(now, { days: back })).replaceAll("-", "");

    return `runs/${day}/`;
  });

  const objects = yield* Effect.forEach(prefixes, (prefix) => runs.list(prefix), { concurrency: 4 });

  return runsOf(objects.flat(), now);
});

/** A run's files, into `<into>/<run>/`. A file that is there already is not fetched again. */
export const pullRun = Effect.fn("pullRun")(function* (run: string, into: string) {
  const runs = yield* Runs;
  const fs = yield* FileSystem.FileSystem;
  const path = yield* Path.Path;

  if (!isRun(run)) {
    return yield* new RunsError({ message: `${run}: not a run's name (pnpm debug:runs list has them)` });
  }

  const objects = yield* runs.list(`runs/${dayOf(run)}/`);

  const wanted = objects.flatMap(({ key }) => {
    const place = placeOfKey(key);

    return place?.run === run ? [{ key, ...place }] : [];
  });

  if (wanted.length === 0) {
    return yield* new RunsError({ message: `${run}: no such run in the bucket` });
  }

  const folder = path.join(into, run);
  yield* fs.makeDirectory(path.join(folder, "samples"), { recursive: true });
  yield* fs.makeDirectory(path.join(folder, "files"), { recursive: true });

  const fetched = yield* Effect.forEach(
    wanted,
    Effect.fnUntraced(function* ({ key, kind, name }) {
      const file = path.join(folder, kind, name);

      if (yield* fs.exists(file)) {
        return 0;
      }

      yield* fs.writeFile(file, yield* runs.get(key));

      return 1;
    }),
    { concurrency: 8 },
  );

  return { folder, files: wanted.length, fetched: fetched.reduce<number>((sum, one) => sum + one, 0) };
});
