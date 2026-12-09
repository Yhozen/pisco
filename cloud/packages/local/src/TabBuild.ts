// SPDX-License-Identifier: GPL-2.0-or-later
// Building in this tab (docs/folded.md#bp6-store-s6): the builder of /play/<v>/builder/ (BP2) run
// in a worker, its events pisco's own InstallEvents (docs/spec/local.md#events), and what it keeps in this origin's
// OPFS (kept.ts). Provided once for the whole page, so a build goes on while a person moves from page to page; a
// page that comes back to it follows the same build from its first event. One build at a time in the browser: the
// builder holds the Web Lock `pisco-build` while it runs, and a removal takes it too.
import type { Cause, Duration } from "effect";
import { Context, Effect, Layer, Option, Predicate, Queue, Schema, SchemaTransformation, Stream } from "effect";
import type { InstallEvent } from "./events.ts";
import { readEvent } from "./events.ts";
import type { BuiltApp, Folder, Hasher, TabJob, TabSpace } from "./kept.ts";
import {
  BuiltApp as BuiltAppSchema,
  builtApps,
  compilerKept,
  freeCompiler,
  inputKept,
  keepInput,
  lastJob,
  markJob,
  removeApp,
  spaceOf,
  TabJob as TabJobSchema,
} from "./kept.ts";

export class TabBuildError extends Schema.TaggedError<TabBuildError>()("TabBuildError", {
  message: Schema.String,
}) {}

// A page with no file asked to follow the build of an app this tab no longer builds: it ended in between.
export class NotBuilding extends Schema.TaggedError<NotBuilding>()("NotBuilding", { app: Schema.String }) {}

// What this browser has for one app's build, asked before it starts.
export const TabHere = Schema.Struct({
  // Whether this browser builds at all: OPFS that can be written and moved in, workers, cross-origin isolation, and
  // not a phone (rung 3 is not for phones).
  supported: Schema.Boolean,
  // The builder's parts are kept: nothing is fetched.
  compiler: Schema.Boolean,
  // The file named is kept in this browser.
  input: Schema.Boolean,
  // This tab builds the app now.
  running: Schema.Boolean,
  // Another tab of this browser builds (this one does not).
  elsewhere: Schema.Boolean,
  last: Schema.NullOr(TabJobSchema),
  built: Schema.NullOr(BuiltAppSchema),
});

export type TabHere = typeof TabHere.Type;

export interface TabStart {
  readonly app: string;
  // The builder's version: the catalogue's `builder.pisco`, the player's that plays what it builds.
  readonly version: string;
  // The file's sha256, kept in this browser (`keep`). Without it, only the build this tab runs is followed.
  readonly input?: string | null;
}

export const notHere = "This browser does not build apps in a tab.";

export const oneAtATime = "A build is running in another tab of this browser. One at a time.";

export const removeLater = "A build is running in this browser; remove it when it ends.";

const noSpace: TabSpace = { apps: 0, compiler: 0, cache: 0, inputs: 0 };

const nothingHere = (supported: boolean): TabHere => ({
  supported,
  compiler: false,
  input: false,
  running: false,
  elsewhere: false,
  last: null,
  built: null,
});

export class TabBuild extends Context.Service<
  TabBuild,
  {
    readonly supported: Effect.Effect<boolean>;
    readonly look: (o: {
      readonly app: string;
      readonly version: string;
      readonly input: string | null;
    }) => Effect.Effect<TabHere, TabBuildError>;
    // The app this tab builds now, or null.
    readonly building: Effect.Effect<string | null>;
    // Whether another tab of this browser builds now (the lock is held, and not by this one).
    readonly elsewhere: Effect.Effect<boolean>;
    // A file the person dropped, kept by its sha256: hashed as it is copied, written whole, then moved to its name.
    readonly keep: (o: { readonly file: Blob; readonly sha256: string }) => Effect.Effect<void, TabBuildError>;
    // The build's events from its first, then as they come, until its `job`. The app this tab builds already is
    // followed, not started again.
    readonly start: (o: TabStart) => Stream.Stream<InstallEvent, TabBuildError | NotBuilding>;
    // Asked of the builder: at the next piece it says `cancelled` (as pisco serve does), then its `job` cancelled;
    // what was done is kept. One that does not answer in `stopWait` is ended here (its step is done again next time).
    readonly stop: Effect.Effect<void>;
    readonly built: Effect.Effect<ReadonlyArray<BuiltApp>, TabBuildError>;
    // A version of an app; a file another app uses stays. Not while a build runs. The bytes given back.
    readonly remove: (o: { readonly app: string; readonly version: string }) => Effect.Effect<number, TabBuildError>;
    // The compiler's parts and the cache. Not while a build runs.
    readonly free: Effect.Effect<void, TabBuildError>;
    readonly space: Effect.Effect<TabSpace, TabBuildError>;
  }
>()("pisco-cloud/local/TabBuild") {
  // A page made at build time: nothing is in a browser there. Its mounts never run; this only answers the types.
  static readonly layerAbsent = Layer.succeed(
    TabBuild,
    TabBuild.of({
      supported: Effect.succeed(false),
      look: () => Effect.succeed(nothingHere(false)),
      building: Effect.succeed(null),
      elsewhere: Effect.succeed(false),
      keep: () => Effect.fail(new TabBuildError({ message: notHere })),
      start: () => Stream.fail(new TabBuildError({ message: notHere })),
      stop: Effect.void,
      built: Effect.succeed([]),
      remove: () => Effect.succeed(0),
      free: Effect.void,
      space: Effect.succeed(noSpace),
    }),
  );

  // This browser: its OPFS, its Web Locks and the builder's worker. `hasher`: web/sha256.mjs's Sha256.
  static readonly layerBrowser = (hasher: () => Hasher) => TabBuild.layerWith(browserParts(hasher));

  // Over parts given: the browser's (layerBrowser) or a test's.
  static readonly layerWith = (parts: BrowserParts) => Layer.sync(TabBuild, () => overParts(parts));

  // A stand-in for the page's tests: what the browser has is given, and a build's events are what the test offers to
  // `events`. Stop answers as the builder does: `cancelled`, then the build's `job` cancelled.
  static readonly layerFake = (tab: FakeTab, events: Queue.Queue<InstallEvent, Cause.Done>) =>
    Layer.succeed(TabBuild, fake(tab, events));
}

// ---- the stand-in ----

export interface FakeTab {
  readonly supported: boolean;
  readonly compiler?: boolean;
  readonly inputs?: ReadonlyArray<string>;
  readonly elsewhere?: boolean;
  readonly last?: TabJob | null;
  readonly built?: ReadonlyArray<BuiltApp>;
  readonly space?: TabSpace;
}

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
              elsewhere: tab.elsewhere ?? false,
              last: tab.last ?? null,
              built: built.find((b) => b.app === app) ?? null,
            }
          : nothingHere(false),
      ),
    building: Effect.sync(() => running),
    elsewhere: Effect.sync(() => tab.elsewhere ?? false),
    keep: ({ sha256 }) =>
      tab.supported
        ? Effect.sync(() => {
            inputs.add(sha256);
          })
        : Effect.fail(new TabBuildError({ message: notHere })),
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
    remove: ({ app, version }) =>
      Effect.sync(() => {
        const gone = built.find((b) => b.app === app && b.version === version);
        built = built.filter((b) => b !== gone);

        return gone?.own ?? 0;
      }),
    free: Effect.void,
    space: Effect.succeed(tab.space ?? noSpace),
  });
};

// ---- over the browser's parts ----

// What the builder's worker is told (web/builder/build.mjs): a build, or to stop it.
export type BuildMessage =
  | {
      readonly start: {
        readonly app: string;
        readonly id: string;
        readonly bundle: string;
        readonly inputs: Readonly<Record<string, Blob>>;
      };
    }
  | { readonly stop: true };

// A worker, as the build uses one.
export interface BuildWorker {
  post(message: BuildMessage): void;
  end(): void;
  // Its events (a message that is not one is left out); an error that ends it, with what it said.
  on(event: (event: InstallEvent) => void, error: (message: string) => void): void;
}

export interface BrowserParts {
  readonly canBuild: () => boolean;
  readonly opfs: () => Promise<Folder>;
  // /play/<v>/builder.json, as it says it (BP2's bundle).
  readonly bundle: (version: string) => Promise<Bundle>;
  readonly spawn: (url: string) => BuildWorker;
  // Whether anyone in this browser holds the lock `pisco-build`.
  readonly lockHeld: () => Promise<boolean>;
  // `f`, holding the lock if it is free; null when it is held.
  readonly withLock: <A>(f: () => Promise<A>) => Promise<A | null>;
  readonly persist: () => Promise<boolean>;
  readonly hasher: () => Hasher;
  readonly stopWait: Duration.Input;
  readonly now: () => number;
}

// An app's inputs, each `{ id, sha256 }` (docs/spec/image.md, `builder.json`) or its id alone (BP2's bundles): read
// as the id.
const BundleInput = Schema.Union([
  Schema.String,
  Schema.Struct({ id: Schema.String }).pipe(
    Schema.decodeTo(
      Schema.String,
      SchemaTransformation.transform({ decode: (input) => input.id, encode: (id) => ({ id }) }),
    ),
  ),
]);

const Bundle = Schema.Struct({
  pisco: Schema.String,
  apps: Schema.Array(Schema.Struct({ name: Schema.String, inputs: Schema.Array(BundleInput) })),
  parts: Schema.Record(Schema.String, Schema.Struct({ sha256: Schema.String, size: Schema.Number })),
});

export type Bundle = typeof Bundle.Type;

export const decodeBundle = Schema.decodeUnknownPromise(Bundle);

const bundleAddress = (version: string) => `/play/${encodeURIComponent(version)}/builder.json`;

const failed = (message: string) => (cause: unknown) =>
  new TabBuildError({
    message: `${message}${Predicate.hasProperty(cause, "message") ? `: ${String(cause.message)}` : ""}`,
  });

// A phone: a coarse pointer and a small screen.
export const isPhone = (): boolean =>
  Predicate.hasProperty(globalThis, "matchMedia") &&
  matchMedia("(pointer: coarse)").matches &&
  matchMedia("(max-width: 48rem)").matches;

const canBuildHere = (): boolean =>
  globalThis.crossOriginIsolated === true &&
  Predicate.hasProperty(globalThis, "Worker") &&
  Predicate.hasProperty(globalThis, "navigator") &&
  Predicate.hasProperty(navigator, "storage") &&
  Predicate.hasProperty(navigator.storage, "getDirectory") &&
  Predicate.hasProperty(globalThis, "FileSystemFileHandle") &&
  Predicate.hasProperty(FileSystemFileHandle.prototype, "createWritable") &&
  Predicate.hasProperty(FileSystemFileHandle.prototype, "move") &&
  !isPhone();

const browserParts = (hasher: () => Hasher): BrowserParts => ({
  canBuild: canBuildHere,
  // The browser's FileSystemDirectoryHandle has every method Folder names (kept.ts); TypeScript's DOM library lacks
  // only `move`, which Folder's files have as optional.
  opfs: () => navigator.storage.getDirectory(),
  bundle: async (version) => {
    const url = bundleAddress(version);
    const response = await fetch(url, { cache: "no-cache" });

    if (!response.ok) {
      throw new Error(`${url}: ${response.status}`);
    }

    return decodeBundle(await response.json());
  },
  spawn: (url) => {
    const worker = new Worker(url, { type: "module" });

    return {
      post: (message) => worker.postMessage(message),
      end: () => worker.terminate(),
      on: (event, error) => {
        worker.addEventListener("message", (said: MessageEvent<unknown>) => Option.map(readEvent(said.data), event));
        worker.addEventListener("error", (event) => {
          event.preventDefault();
          error(event.message);
        });
      },
    };
  },
  lockHeld: async () => {
    if (!Predicate.hasProperty(navigator, "locks")) {
      return false;
    }

    const { held } = await navigator.locks.query();

    return (held ?? []).some((lock) => lock.name === "pisco-build");
  },
  withLock: (f) =>
    Predicate.hasProperty(navigator, "locks")
      ? navigator.locks.request("pisco-build", { ifAvailable: true }, (lock) => (lock === null ? null : f()))
      : f(),
  persist: () => navigator.storage.persist().catch(() => false),
  hasher,
  stopWait: "10 seconds",
  now: () => Date.now(),
});

interface Running {
  readonly id: string;
  readonly app: string;
  readonly worker: BuildWorker;
  readonly events: Array<InstallEvent>;
  readonly listeners: Set<(event: InstallEvent | null) => void>;
  ended: boolean;
}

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
    build.worker.end();

    for (const listener of build.listeners) {
      listener(null);
    }
  }
};

// A listener that gives a build's events to a stream's queue; null ends it.
const forward = (queue: Queue.Queue<InstallEvent, TabBuildError | Cause.Done>) => (event: InstallEvent | null) => {
  if (event === null) {
    Queue.endUnsafe(queue);
  } else {
    Queue.offerUnsafe(queue, event);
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

const overParts = (parts: BrowserParts): TabBuild["Service"] => {
  let current: Running | null = null;
  const live = () => (current !== null && !current.ended ? current : null);

  const rooted = <A>(what: string, f: (root: Folder) => Promise<A>) =>
    Effect.tryPromise({ try: async () => f(await parts.opfs()), catch: failed(what) });

  const unreadable = "This browser's storage could not be read";

  const bundle = (version: string) =>
    Effect.tryPromise({
      try: () => parts.bundle(version),
      catch: failed("The builder could not be read from this site"),
    });

  // Under the builder's lock: nothing builds while it runs.
  const locked = <A>(what: string, f: (root: Folder) => Promise<A>) =>
    rooted(what, (root) => parts.withLock(() => f(root))).pipe(
      Effect.flatMap((done) =>
        done === null ? Effect.fail(new TabBuildError({ message: removeLater })) : Effect.succeed(done),
      ),
    );

  const begin = Effect.fnUntraced(function* ({ app, version, input }: TabStart) {
    if (input === undefined || input === null) {
      return yield* new NotBuilding({ app });
    }

    if (yield* Effect.promise(parts.lockHeld)) {
      return yield* new TabBuildError({ message: oneAtATime });
    }

    const json = yield* bundle(version);
    const inputId = json.apps.find((a) => a.name === app)?.inputs[0];

    if (inputId === undefined) {
      return yield* new TabBuildError({ message: `This site's builder does not build ${app}.` });
    }

    const file = yield* rooted("The file could not be read from this browser", (root) => inputKept(root, input));

    if (file === null) {
      return yield* new TabBuildError({ message: "The file is no longer in this browser. Drop it again." });
    }

    // Kept when the browser is short of space, if it lets this site ask. Asked, not waited for: Firefox asks the
    // person, and its promise stays pending until they answer, so a build that waited would not start.
    yield* Effect.sync(() => void parts.persist());

    const id = `${app}-${parts.now().toString(36)}`;
    const worker = parts.spawn(`/play/${encodeURIComponent(version)}/builder/build.mjs`);
    const build: Running = { id, app, worker, events: [], listeners: new Set(), ended: false };

    worker.on(
      (event) => tell(build, event),
      (message) => {
        tell(build, { event: "error", message: message || "The builder stopped." });
        tell(build, { event: "job", id, app, state: "failed" });
      },
    );

    worker.post({ start: { app, id, bundle: bundleAddress(version), inputs: { [inputId]: file } } });
    current = build;

    return build;
  });

  // A builder that did not stop at its next piece (the lifter runs in one go: a game's takes minutes) is ended here.
  // It wrote its build down as running; this writes it cancelled, so the next visit offers to go on.
  const kill = (build: Running) =>
    Effect.gen(function* () {
      if (build.ended) {
        return;
      }

      build.worker.end();
      yield* Effect.ignore(rooted("", (root) => markJob(root, build.id, "cancelled")));
      tell(build, {
        event: "log",
        text: "The builder did not stop at its next piece and was ended: the step it was in is done again next time.",
      });
      tell(build, { event: "cancelled", id: build.id, app: build.app, removed: [] });
      tell(build, { event: "job", id: build.id, app: build.app, state: "cancelled" });
    });

  return TabBuild.of({
    supported: Effect.sync(parts.canBuild),
    look: ({ app, version, input }) => {
      if (!parts.canBuild()) {
        return Effect.succeed(nothingHere(false));
      }

      const running = live()?.app === app;
      const mine = live() !== null;

      return Effect.all([
        bundle(version).pipe(
          Effect.map((json) => Object.values(json.parts)),
          Effect.orElseSucceed(() => []),
        ),
        rooted(unreadable, async (root) => {
          // The lock asked before and after the builds are read: a build is said stopped only when both say no
          // build runs.
          const before = await parts.lockHeld();
          const said = await lastJob(root, app, true);

          const kept = {
            input: input === null ? false : (await inputKept(root, input)) !== null,
            built: (await builtApps(root)).find((b) => b.app === app && b.version === version) ?? null,
          };

          const held = before || (await parts.lockHeld());
          const stopped = said?.state === "running" && !held && !running;

          return { ...kept, held, last: stopped ? { ...said, state: "interrupted" as const } : said };
        }),
      ]).pipe(
        Effect.flatMap(([bundleParts, kept]) =>
          rooted(unreadable, async (root) => ({
            supported: true,
            compiler: await compilerKept(root, bundleParts),
            input: kept.input,
            running,
            elsewhere: kept.held && !mine,
            last: kept.last,
            built: kept.built,
          })),
        ),
      );
    },
    building: Effect.sync(() => live()?.app ?? null),
    elsewhere: Effect.promise(async () => live() === null && (await parts.lockHeld())),
    keep: ({ file, sha256 }) =>
      parts.canBuild()
        ? rooted("The file could not be kept in this browser", (root) => keepInput(root, file, sha256, parts.hasher()))
        : Effect.fail(new TabBuildError({ message: notHere })),
    start: (o) =>
      Stream.unwrap(
        Effect.suspend(() => {
          const build = live();

          if (build !== null) {
            return build.app === o.app
              ? Effect.succeed(build)
              : Effect.fail(
                  new TabBuildError({
                    message: "This tab is building another app. One build at a time: stop it first, or wait for it.",
                  }),
                );
          }

          return begin(o);
        }).pipe(Effect.map(follow)),
      ),
    stop: Effect.suspend(() => {
      const build = live();

      if (build === null) {
        return Effect.void;
      }

      build.worker.post({ stop: true });

      return Effect.asVoid(Effect.forkDetach(Effect.andThen(Effect.sleep(parts.stopWait), kill(build))));
    }),
    built: rooted(unreadable, builtApps),
    remove: ({ app, version }) => locked(`${app} could not be removed`, (root) => removeApp(root, app, version)),
    free: locked("The compiler could not be removed", freeCompiler),
    space: rooted(unreadable, spaceOf),
  });
};
