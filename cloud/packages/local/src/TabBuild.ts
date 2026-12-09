// SPDX-License-Identifier: GPL-2.0-or-later
// Building in this tab (docs/building-in-the-page.md#bp6-the-stores-s6): the builder of /play/<v>/builder/ (BP2) run
// in a worker, its events pisco's own InstallEvents (docs/spec/local.md#events), and what it keeps in this origin's
// OPFS (kept.ts). Provided once for the whole page, so a build goes on while a person moves from page to page; a
// page that comes back to it follows the same build from its first event. One build at a time.
import type { Cause } from "effect";
import { Context, Effect, Layer, Option, Predicate, Queue, Schema, Stream } from "effect";
import type { InstallEvent } from "./events.ts";
import { readEvent } from "./events.ts";
import type { BuiltApp, Folder, TabJob, TabSpace } from "./kept.ts";
import {
  BuiltApp as BuiltAppSchema,
  builtApps,
  compilerKept,
  inputKept,
  keepInput,
  lastJob,
  removeApp,
  spaceOf,
  TabJob as TabJobSchema,
} from "./kept.ts";

export class TabBuildError extends Schema.TaggedError<TabBuildError>()("TabBuildError", {
  message: Schema.String,
}) {}

// What this browser has for one app's build, asked before it starts.
export const TabHere = Schema.Struct({
  // Whether this browser can build at all: OPFS that can be written, workers, cross-origin isolation.
  supported: Schema.Boolean,
  // The builder's parts are kept: nothing is fetched.
  compiler: Schema.Boolean,
  // The file named is kept in this browser.
  input: Schema.Boolean,
  // This tab builds the app now.
  running: Schema.Boolean,
  last: Schema.NullOr(TabJobSchema),
  built: Schema.NullOr(BuiltAppSchema),
});

export type TabHere = typeof TabHere.Type;

export interface TabStart {
  readonly app: string;
  // The builder's version: the catalogue's `builder.pisco`, the player's that plays what it builds.
  readonly version: string;
  // The file's sha256, kept in this browser (`keep`).
  readonly input: string;
}

export class TabBuild extends Context.Service<
  TabBuild,
  {
    readonly supported: Effect.Effect<boolean>;
    readonly look: (o: {
      readonly app: string;
      readonly version: string;
      readonly input: string | null;
    }) => Effect.Effect<TabHere, TabBuildError>;
    // A file the person dropped, kept by its sha256 (written whole, then moved to its name).
    readonly keep: (o: { readonly file: Blob; readonly sha256: string }) => Effect.Effect<void, TabBuildError>;
    // The build's events from its first, then as they come, until its `job`. The app this tab builds already is
    // followed, not started again.
    readonly start: (o: TabStart) => Stream.Stream<InstallEvent, TabBuildError>;
    // Asked of the builder: at the next piece it says `cancelled` (as pisco serve does), then its `job` cancelled;
    // what was done is kept.
    readonly stop: Effect.Effect<void>;
    readonly built: Effect.Effect<ReadonlyArray<BuiltApp>, TabBuildError>;
    // Every version of an app; a file another app uses stays.
    readonly remove: (app: string) => Effect.Effect<void, TabBuildError>;
    readonly space: Effect.Effect<TabSpace, TabBuildError>;
  }
>()("pisco-cloud/local/TabBuild") {
  // A page made at build time: nothing is in a browser there. Its mounts never run; this only answers the types.
  static readonly layerAbsent = Layer.succeed(
    TabBuild,
    TabBuild.of({
      supported: Effect.succeed(false),
      look: () => Effect.succeed(nothingHere(false)),
      keep: () => Effect.fail(new TabBuildError({ message: unsupported })),
      start: () => Stream.fail(new TabBuildError({ message: unsupported })),
      stop: Effect.void,
      built: Effect.succeed([]),
      remove: () => Effect.void,
      space: Effect.succeed({ apps: 0, compiler: 0, cache: 0, inputs: 0 }),
    }),
  );

  // This browser's OPFS and the builder's worker.
  static readonly layerBrowser = Layer.sync(TabBuild, () => browser());

  // A stand-in for the tests: what the browser has is given, and a build's events are what the test offers to
  // `events`. Stop answers as the builder does: `cancelled`, then the build's `job` cancelled.
  static readonly layerFake = (tab: FakeTab, events: Queue.Queue<InstallEvent, Cause.Done>) =>
    Layer.succeed(TabBuild, fake(tab, events));
}

export interface FakeTab {
  readonly supported: boolean;
  readonly compiler?: boolean;
  readonly inputs?: ReadonlyArray<string>;
  readonly last?: TabJob | null;
  readonly built?: ReadonlyArray<BuiltApp>;
  readonly space?: TabSpace;
}

const unsupported = "This browser cannot build here.";

const nothingHere = (supported: boolean): TabHere => ({
  supported,
  compiler: false,
  input: false,
  running: false,
  last: null,
  built: null,
});

const fake = (tab: FakeTab, events: Queue.Queue<InstallEvent, Cause.Done>): TabBuild["Service"] => {
  let running: string | null = null;
  const inputs = new Set(tab.inputs ?? []);
  let built = [...(tab.built ?? [])];

  return TabBuild.of({
    supported: Effect.succeed(tab.supported),
    look: ({ app, input }) =>
      Effect.sync(() =>
        tab.supported
          ? {
              supported: true,
              compiler: tab.compiler ?? false,
              input: input !== null && inputs.has(input),
              running: running === app,
              last: tab.last ?? null,
              built: built.find((b) => b.app === app) ?? null,
            }
          : nothingHere(false),
      ),
    keep: ({ sha256 }) =>
      tab.supported
        ? Effect.sync(() => {
            inputs.add(sha256);
          })
        : Effect.fail(new TabBuildError({ message: unsupported })),
    start: ({ app }) =>
      Stream.fromQueue(events).pipe(
        Stream.onStart(
          Effect.sync(() => {
            running = app;
          }),
        ),
        Stream.takeUntil((event) => event.event === "job"),
        Stream.ensuring(
          Effect.sync(() => {
            running = null;
          }),
        ),
      ),
    stop: Effect.suspend(() =>
      running === null
        ? Effect.void
        : Effect.asVoid(
            Queue.offerAll(events, [
              { event: "cancelled", id: "fake", app: running, removed: [] },
              { event: "job", id: "fake", app: running, state: "cancelled" },
            ]),
          ),
    ),
    built: Effect.sync(() => built),
    remove: (app) =>
      Effect.sync(() => {
        built = built.filter((b) => b.app !== app);
      }),
    space: Effect.succeed(tab.space ?? { apps: 0, compiler: 0, cache: 0, inputs: 0 }),
  });
};

// ---- the browser ----

const Bundle = Schema.Struct({
  pisco: Schema.String,
  apps: Schema.Array(Schema.Struct({ name: Schema.String, inputs: Schema.Array(Schema.String) })),
  parts: Schema.Record(Schema.String, Schema.Struct({ sha256: Schema.String, size: Schema.Number })),
});

const decodeBundle = Schema.decodeUnknownEffect(Bundle);

const bundleAddress = (version: string) => `/play/${encodeURIComponent(version)}/builder.json`;

const failed = (message: string) => (cause: unknown) =>
  new TabBuildError({
    message: `${message}${Predicate.hasProperty(cause, "message") ? `: ${String(cause.message)}` : ""}`,
  });

const canBuild = (): boolean =>
  globalThis.crossOriginIsolated === true &&
  Predicate.hasProperty(globalThis, "Worker") &&
  Predicate.hasProperty(globalThis, "navigator") &&
  Predicate.hasProperty(navigator, "storage") &&
  Predicate.hasProperty(navigator.storage, "getDirectory") &&
  Predicate.hasProperty(globalThis, "FileSystemFileHandle") &&
  Predicate.hasProperty(FileSystemFileHandle.prototype, "createWritable");

// The browser's FileSystemDirectoryHandle has every method Folder names (kept.ts); TypeScript's DOM library lacks only
// `move`, which Folder's files have as optional.
const opfs = (): Promise<Folder> => navigator.storage.getDirectory();

// Whether a build runs in this browser, in any tab: the builder holds the lock `pisco-build` while it runs.
const lockHeld = async (): Promise<boolean> => {
  if (!Predicate.hasProperty(navigator, "locks")) {
    return false;
  }

  const { held } = await navigator.locks.query();

  return (held ?? []).some((lock) => lock.name === "pisco-build");
};

interface Running {
  readonly app: string;
  readonly worker: Worker;
  readonly events: Array<InstallEvent>;
  readonly listeners: Set<(event: InstallEvent | null) => void>;
  ended: boolean;
}

// A listener that gives a build's events to a stream's queue; null ends it.
const forward = (queue: Queue.Queue<InstallEvent, TabBuildError | Cause.Done>) => (event: InstallEvent | null) => {
  if (event === null) {
    Queue.endUnsafe(queue);
  } else {
    Queue.offerUnsafe(queue, event);
  }
};

const tell = (build: Running, event: InstallEvent) => {
  if (build.ended) {
    return;
  }

  build.events.push(event);

  for (const listener of build.listeners) {
    listener(event);
  }

  if (event.event === "job") {
    build.ended = true;
    build.worker.terminate();

    for (const listener of build.listeners) {
      listener(null);
    }
  }
};

// Its events from the first, then as they come; the stream ends with the build, and leaving it leaves the build.
const follow = (build: Running): Stream.Stream<InstallEvent, TabBuildError> =>
  Stream.callback<InstallEvent, TabBuildError>((queue) =>
    Effect.acquireRelease(
      Effect.sync(() => {
        for (const event of build.events) {
          Queue.offerUnsafe(queue, event);
        }

        const listener = forward(queue);

        if (build.ended) {
          Queue.endUnsafe(queue);
        } else {
          build.listeners.add(listener);
        }

        return listener;
      }),
      (listener) => Effect.sync(() => build.listeners.delete(listener)),
    ),
  );

const bundle = (version: string) =>
  Effect.tryPromise({
    try: async () => {
      const response = await fetch(bundleAddress(version), { cache: "no-cache" });

      if (!response.ok) {
        throw new Error(`${bundleAddress(version)}: ${response.status}`);
      }

      const json: unknown = await response.json();

      return json;
    },
    catch: failed("The builder could not be read from this site"),
  }).pipe(
    Effect.flatMap((json) =>
      Effect.mapError(decodeBundle(json), (error) => new TabBuildError({ message: error.message })),
    ),
  );

const rooted = <A>(what: string, f: (root: Folder) => Promise<A>) =>
  Effect.tryPromise({ try: async () => f(await opfs()), catch: failed(what) });

const browser = (): TabBuild["Service"] => {
  let current: Running | null = null;

  const begin = ({ app, version, input }: TabStart) =>
    Effect.gen(function* () {
      const json = yield* bundle(version);
      const id = json.apps.find((a) => a.name === app)?.inputs[0];

      if (id === undefined) {
        return yield* new TabBuildError({ message: `This site's builder does not build ${app}.` });
      }

      const file = yield* Effect.tryPromise({
        try: async () => inputKept(await opfs(), input),
        catch: failed("The file could not be read from this browser"),
      });

      if (file === null) {
        return yield* new TabBuildError({ message: "The file is no longer in this browser. Drop it again." });
      }

      // Kept when the browser is short of space, if it lets this site ask.
      yield* Effect.promise(() => navigator.storage.persist().catch(() => false));

      const worker = new Worker(`/play/${encodeURIComponent(version)}/builder/build.mjs`, { type: "module" });
      const build: Running = { app, worker, events: [], listeners: new Set(), ended: false };

      worker.addEventListener("message", (message: MessageEvent<unknown>) => {
        Option.map(readEvent(message.data), (event) => tell(build, event));
      });

      worker.addEventListener("error", (error) => {
        error.preventDefault();
        tell(build, { event: "error", message: error.message || "The builder stopped." });
        tell(build, { event: "job", id: "", app, state: "failed" });
      });

      worker.postMessage({ start: { app, bundle: bundleAddress(version), inputs: { [id]: file } } });
      current = build;

      return build;
    });

  return TabBuild.of({
    supported: Effect.sync(canBuild),
    look: ({ app, version, input }) => {
      if (!canBuild()) {
        return Effect.succeed(nothingHere(false));
      }

      const running = current !== null && !current.ended && current.app === app;

      return Effect.all([
        bundle(version).pipe(
          Effect.map((json) => Object.values(json.parts)),
          Effect.orElseSucceed(() => []),
        ),
        rooted("This browser's storage could not be read", async (root) => ({
          held: await lockHeld(),
          input: input === null ? false : (await inputKept(root, input)) !== null,
          built: (await builtApps(root)).find((b) => b.app === app && b.version === version) ?? null,
        })),
      ]).pipe(
        Effect.flatMap(([parts, kept]) =>
          rooted("This browser's storage could not be read", async (root) => ({
            supported: true,
            compiler: await compilerKept(root, parts),
            input: kept.input,
            running,
            last: await lastJob(root, app, kept.held || running),
            built: kept.built,
          })),
        ),
      );
    },
    keep: ({ file, sha256 }) =>
      canBuild()
        ? rooted("The file could not be kept in this browser", (root) => keepInput(root, file, sha256))
        : Effect.fail(new TabBuildError({ message: unsupported })),
    start: (o) =>
      Stream.unwrap(
        Effect.suspend(() => {
          if (current !== null && !current.ended) {
            return current.app === o.app
              ? Effect.succeed(current)
              : Effect.fail(
                  new TabBuildError({
                    message: `This tab is building another app. One build at a time: stop it first, or wait for it.`,
                  }),
                );
          }

          return begin(o);
        }).pipe(Effect.map(follow)),
      ),
    stop: Effect.sync(() => {
      const build = current;

      if (build === null || build.ended) {
        return;
      }

      build.worker.postMessage({ stop: true });
      // The builder ends at its next piece; one that does not answer is ended here.
      setTimeout(() => {
        if (!build.ended) {
          tell(build, { event: "cancelled", id: "", app: build.app, removed: [] });
          tell(build, { event: "job", id: "", app: build.app, state: "cancelled" });
        }
      }, 10_000);
    }),
    built: rooted("This browser's storage could not be read", builtApps),
    remove: (app) => rooted(`${app} could not be removed`, (root) => removeApp(root, app)),
    space: rooted("This browser's storage could not be read", spaceOf),
  });
};
