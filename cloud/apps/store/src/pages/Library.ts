// SPDX-License-Identifier: GPL-2.0-or-later
// Your library (S5, docs/design/store/library.html): the store on a person's computer, served by PISCO. What is
// installed, what is building, what PISCO keeps on this computer, and an installer dropped here to build it. Read from
// PISCO every two seconds while the page is open, so a build started elsewhere shows up. On the web this address is
// the site's, and says where the library is.
import { Effect, Layer, Option, Schedule, Schema, Stream } from "effect";
import { AsyncResult } from "effect/reactivity";
import { FetchHttpClient } from "effect/http";
import { Command, Component, Mount, Router, UiSchema } from "effect/ui";
import { Html, HtmlFiles } from "effect/ui/html";
import type { LocalError } from "@pisco-cloud/local/Local";
import { BuiltApp, TabSpace } from "@pisco-cloud/local/kept";
import { InstalledApp, Job, Local, LocalUnreachable, Space } from "@pisco-cloud/local/Local";
import { TabBuild } from "@pisco-cloud/local/TabBuild";
import { CatalogueApp } from "../catalogue/app.ts";
import { ReadApps } from "../catalogue/Catalogue.ts";
import { fileSize, mb, verbOf } from "../catalogue/words.ts";
import { DropIcon } from "../components/icons.ts";
import { SystemDot } from "../components/marks.ts";
import { Poster, TitleCard } from "../components/Poster.ts";
import { Drag, FollowDrag, PersonsFile } from "../file/browser.ts";
import { StoreRoute } from "../routes.ts";
import { arrive, button, heading, label, linkButton, muted, num, panel, row, small, title } from "../ui/style.ts";

const Shelf = UiSchema.TaggedEnum({
  Asking: {},
  // This page is not PISCO's: the site's, on the web.
  Away: {},
  Here: { apps: Schema.Array(InstalledApp), space: Space, jobs: Schema.Array(Job) },
});

type Shelf = typeof Shelf.Type;

// An installer dropped on the page, as it goes: sent to PISCO, then an install started, or not a file it knows.
const Drop = UiSchema.TaggedEnum({
  Waiting: {},
  Sending: { name: Schema.String, size: Schema.Number },
  Unknown: { name: Schema.String, size: Schema.Number, sha256: Schema.String },
  Failed: { message: Schema.String },
});

export const LibraryMessage = UiSchema.TaggedEnum({
  ReadLibrary: { apps: Schema.Array(InstalledApp), space: Space, jobs: Schema.Array(Job) },
  FoundNoPisco: {},
  Dragged: { drag: Drag },
  ClickedChoose: {},
  ChoseFiles: { files: Schema.Array(PersonsFile) },
  StartedBuild: { job: Schema.String, app: Schema.String },
  FoundUnknownFile: { name: Schema.String, size: Schema.Number, sha256: Schema.String },
  FailedDrop: { message: Schema.String },
  ClickedRemove: { name: Schema.String },
  ClickedKeep: {},
  ClickedSure: { name: Schema.String },
  EndedRemove: { message: Schema.NullOr(Schema.String) },
});

export type LibraryMessage = typeof LibraryMessage.Type;

// The file's bytes to PISCO, which keeps them if a recipe names them; then the install of the first app that does.
// The install is started (not streamed): the build page follows it, and a page opened again follows it too.
export class SendInstaller extends Command.Service<SendInstaller>()("store/library/SendInstaller", {
  args: { file: PersonsFile },
  success: LibraryMessage,
}) {
  static readonly layer = this.toLayer(
    Effect.map(
      Local,
      (local) =>
        ({ file }) =>
          Effect.tryPromise({
            try: () => file.arrayBuffer(),
            catch: () => new LocalUnreachable({ message: `${file.name} could not be read from your disk.` }),
          }).pipe(
            Effect.flatMap((bytes) => local.keep(new Uint8Array(bytes))),
            Effect.flatMap((kept): Effect.Effect<LibraryMessage, LocalError> => {
              const first = kept.apps[0];

              return first === undefined
                ? Effect.succeed(
                    LibraryMessage.FoundUnknownFile({ name: file.name, size: file.size, sha256: kept.sha256 }),
                  )
                : local
                    .start({ app: first.app, fetch: false })
                    .pipe(Effect.map((job) => LibraryMessage.StartedBuild({ job: job.id, app: first.app })));
            }),
            Effect.catch((error) => Effect.succeed(LibraryMessage.FailedDrop({ message: error.message }))),
          ),
    ),
  );
}

export class RemoveApp extends Command.Service<RemoveApp>()("store/library/RemoveApp", {
  args: { name: Schema.String },
  success: LibraryMessage,
}) {
  static readonly layer = this.toLayer(
    Effect.map(
      Local,
      (local) =>
        ({ name }) =>
          local.remove(name).pipe(
            Effect.as(LibraryMessage.EndedRemove({ message: null })),
            Effect.catch((error) => Effect.succeed(LibraryMessage.EndedRemove({ message: error.message }))),
          ),
    ),
  );
}

const read = (local: Local["Service"]) =>
  Effect.all([local.apps, local.space, local.jobs], { concurrency: "unbounded" }).pipe(
    Effect.map(([apps, space, jobs]) => LibraryMessage.ReadLibrary({ apps, space, jobs })),
    Effect.orElseSucceed(() => LibraryMessage.FoundNoPisco()),
  );

// What PISCO has, now and every two seconds, while the page shows it; on the web, asked once (the answer is Away,
// and the page that shows Away has no mount).
export const ReadShelf = Mount.makeStream("ReadShelf", {}, () =>
  Stream.unwrap(Effect.map(Local, (local) => Stream.fromEffectSchedule(read(local), Schedule.spaced("2 seconds")))),
);

const decodeApp = Schema.decodeUnknownOption(CatalogueApp);

const catalogueOf = (app: InstalledApp): CatalogueApp | null => Option.getOrNull(decodeApp(app.catalogue ?? null));

const titleOf = (app: InstalledApp) => catalogueOf(app)?.title ?? app.display_name ?? app.name;

// An app being built may be in the library already (built again), or not yet.
const nameOf = (app: string, apps: ReadonlyArray<InstalledApp>) => {
  const installed = apps.find((a) => a.name === app);

  return installed === undefined ? app : titleOf(installed);
};

const building = (jobs: ReadonlyArray<Job>) => jobs.filter(({ state }) => state === "queued" || state === "running");

// The parts of what PISCO keeps, with the mock's colours.
const PARTS = [
  ["apps", "Apps", "var(--color-power)"],
  ["compiler", "The compiler", "var(--color-kind-free)"],
  ["cache", "Its cache", "var(--color-kind-yours)"],
  ["inputs", "Your installers", "var(--color-level-plays)"],
  ["saves", "Saves", "var(--color-level-starts)"],
] as const;

// A row of the list: its poster, its name and what is known of it, and what can be done with it. On a phone, what
// can be done goes under the rest.
const ITEM =
  "grid grid-cols-[6.5rem_1fr_auto] items-center gap-4 border-b border-rule py-3 max-[36rem]:grid-cols-[4.5rem_1fr] max-[36rem]:[&>:last-child]:col-span-full";

const ITEM_NAME = "font-serif text-md leading-[1.3] font-semibold";

const ITEM_META = "mt-[0.2rem] flex flex-wrap gap-3 text-xs text-muted";

const LIST = "grid border-t border-rule";

// A group's heading; the first has nothing above it. Bold, as a browser's h2 is in the mock: so is what follows it.
const GROUP = "mt-8 mb-3 flex items-baseline gap-3 font-bold first-of-type:mt-0";

const SIDE_LINK =
  "flex justify-between rounded-sm px-[0.6rem] py-[0.45rem] text-sm text-ink-2 no-underline aria-[current]:bg-surface-2 aria-[current]:font-medium aria-[current]:text-ink";

export const LibraryPageNoDeps = Html.component({
  name: "LibraryPage",
  model: Schema.Struct({ shelf: Shelf, drop: Drop, over: Schema.Boolean, removing: Schema.NullOr(Schema.String) }),
  message: LibraryMessage,
  // What PISCO has is read again when a person comes back.
  restore: false,
}).make({
  init: () => ({ shelf: Shelf.Asking(), drop: Drop.Waiting(), over: false, removing: null }),
  update: ($, message) => {
    const take = (files: ReadonlyArray<File>) => {
      const [file] = files;

      return file === undefined
        ? $.evolve({ over: false })
        : $.evolve({ over: false, drop: Drop.Sending({ name: file.name, size: file.size }) }).run(
            SendInstaller.make({ file }),
          );
    };

    return LibraryMessage.match(message, {
      ReadLibrary: ({ apps, space, jobs }) => $.evolve({ shelf: Shelf.Here({ apps, space, jobs }) }),
      FoundNoPisco: () => $.evolve({ shelf: Shelf.Away() }),
      Dragged: ({ drag }) =>
        Drag.match(drag, {
          Entered: () => $.evolve({ over: true }),
          Left: () => $.evolve({ over: false }),
          Dropped: ({ files }) => take(files),
        }),
      ClickedChoose: () => $.run(HtmlFiles.pick(({ files }) => LibraryMessage.ChoseFiles({ files }))),
      ChoseFiles: ({ files }) => take(files),
      StartedBuild: ({ job, app }) =>
        $.evolve({ drop: Drop.Waiting() }).run(
          Router.push(StoreRoute, StoreRoute.Build({ search: { job, app } })).pipe(Command.asNoop),
        ),
      FoundUnknownFile: ({ name, size, sha256 }) => $.evolve({ drop: Drop.Unknown({ name, size, sha256 }) }),
      FailedDrop: ({ message: why }) => $.evolve({ drop: Drop.Failed({ message: why }) }),
      ClickedRemove: ({ name }) => $.evolve({ removing: name }),
      ClickedKeep: () => $.evolve({ removing: null }),
      ClickedSure: ({ name }) => $.evolve({ removing: null }).run(RemoveApp.make({ name })),
      EndedRemove: ({ message: why }) => (why === null ? $ : $.evolve({ drop: Drop.Failed({ message: why }) })),
    });
  },
  view: (h, model) => {
    const head = (summary: string | null) =>
      h.header
        .class("flex flex-wrap items-end justify-between gap-4 pt-8 pb-6")
        .children(
          h.div
            .class("[&>*+*]:mt-4")
            .children(
              h.h1.class(title).children("Your library"),
              summary !== null && h.p.class(small, muted).children(summary),
            ),
          h.div
            .class(row)
            .children(h.a.class(button()).attr("href", StoreRoute.Apps.href()).children("Find more apps")),
        );

    const DropZone = h.div
      .class(
        "mb-6 flex items-center gap-3 rounded-md border-[1.5px] border-dashed border-rule-strong px-4 py-3 text-sm text-muted transition-colors duration-(--t-fast) data-drag-over:border-power data-drag-over:bg-[color-mix(in_oklab,var(--color-power)_5%,transparent)] data-drag-over:text-ink [&_svg]:size-5",
      )
      .attrs({ "data-drag-over": model.over ? "" : undefined, role: "group", "aria-label": "Build an installer" })
      .onMount(FollowDrag().pipe(Mount.map((drag) => LibraryMessage.Dragged({ drag }))))
      .children(
        DropIcon(h),
        Drop.match(model.drop, {
          Waiting: () =>
            h.span(
              "Drop an installer here to build it, or ",
              h.button
                .class(linkButton)
                .attr("type", "button")
                .on("click", LibraryMessage.ClickedChoose())
                .children("choose one"),
              ". It is checked first; nothing starts without you.",
            ),
          Sending: ({ name, size }) =>
            h.span.attr("role", "status").children(`Giving ${name} (${fileSize(size)}) to PISCO, which checks it…`),
          Unknown: ({ name, size, sha256 }) =>
            h.span
              .attr("role", "status")
              .children(
                `${name}, ${fileSize(size)}, is not a file any recipe names (sha256 ${sha256.slice(0, 12)}…). PISCO did not keep it. `,
                h.a.attr("href", StoreRoute.Check.href()).children("What it may be"),
              ),
          Failed: ({ message: why }) => h.span.attr("role", "alert").children(why),
        }),
      );

    const Row = (app: InstalledApp) => {
      const entry = catalogueOf(app);
      const title = titleOf(app);
      const verb = entry === null ? "Run" : verbOf(entry);
      const sure = model.removing === app.name;

      return h.div
        .key(app.name)
        .class(ITEM)
        .children(
          entry === null
            ? TitleCard(h, title, { corners: "sm", compact: true })
            : Poster(h, entry, { corners: "sm", compact: true }),
          h.div(
            h.div.class(ITEM_NAME).children(title),
            h.div
              .class(ITEM_META)
              .children(
                entry !== null && SystemDot(h, entry),
                app.bytes !== undefined && h.span.class(num).children(mb(app.bytes)),
                h.span(app.source === "built" ? "built here" : "from the catalogue"),
                app.saves === true && h.span("its saves are on this computer"),
              ),
          ),
          sure
            ? h.div
                .class(row)
                .attrs({ role: "group", "aria-label": `Remove ${title}?` })
                .children(
                  h.span.class(small).children(app.saves === true ? "Remove it? Its saves are kept." : "Remove it?"),
                  h.button
                    .class(button("primary"))
                    .attr("type", "button")
                    .on("click", LibraryMessage.ClickedSure({ name: app.name }))
                    .children("Remove"),
                  h.button
                    .class(button())
                    .attr("type", "button")
                    .on("click", LibraryMessage.ClickedKeep())
                    .children("Keep"),
                )
            : h.div.class(row).children(
                app.play !== undefined &&
                  app.play !== null &&
                  h.a
                    .class(button("primary"))
                    .attrs({ href: app.play, rel: "external", "aria-label": `${verb} ${title}` })
                    .children(verb),
                h.button
                  .class(button("quiet"))
                  .attrs({ type: "button", "aria-label": `Remove ${title}` })
                  .on("click", LibraryMessage.ClickedRemove({ name: app.name }))
                  .children("Remove"),
              ),
        );
    };

    const Storage = (space: Space) => {
      const total = PARTS.reduce((sum, [key]) => sum + space[key], 0);

      return h.div.class("grid gap-2 rounded-md border border-rule bg-surface p-4 text-sm leading-[1.55]").children(
        h.b(mb(total)),
        h.div
          .class("flex h-[6px] overflow-hidden rounded-[3px] bg-surface-2")
          .attr("aria-hidden", "true")
          .children(
            PARTS.map(([key, , colour]) =>
              h.i
                .key(key)
                .class("block")
                .style({ width: `${total === 0 ? 0 : (space[key] / total) * 100}%`, background: colour }),
            ),
          ),
        h.dl
          .class("grid grid-cols-[auto_1fr_auto] items-center gap-x-[0.6rem] gap-y-[0.3rem] text-xs leading-[1.55]")
          .children(
            PARTS.flatMap(([key, name, colour]) => [
              h.dt.key(`${key}-mark`).class("size-[0.6rem] rounded-[2px]").style({ background: colour }),
              h.dd.key(`${key}-name`).children(name),
              h.dd.key(`${key}-size`).class(num, "text-right text-muted").children(mb(space[key])),
            ]),
          ),
        h.p.class(small, muted).children("All of it is in ", h.span.class(num).children(space.home), "."),
      );
    };

    const Building = (jobs: ReadonlyArray<Job>, apps: ReadonlyArray<InstalledApp>) =>
      jobs.map((job) =>
        h.div
          .key(job.id)
          .class(ITEM)
          .children(
            TitleCard(h, job.app, { corners: "sm", compact: true }),
            h.div(
              h.div.class(ITEM_NAME).children(nameOf(job.app, apps)),
              h.div
                .class(ITEM_META)
                .children(h.span(job.state === "queued" ? "Waiting for the build before it" : "Building")),
            ),
            h.div.class(row).children(
              h.a
                .class(button())
                .attr("href", StoreRoute.Build.href({ search: { job: job.id, app: job.app } }))
                .children("Watch"),
            ),
          ),
      );

    // Away, nothing more is asked: the site has no library.
    const root = Shelf.is("Away")(model.shelf) ? h.div : h.div.onMount(ReadShelf());

    return Shelf.match(model.shelf, {
      Asking: () => root.children(head(null), h.p.class(muted).children("Asking PISCO what is on this computer…")),
      Away: () =>
        root.children(
          head(null),
          BuiltHere(h, { key: "built-here" }),
          h.div
            .class(panel, arrive, "gap-4")
            .children(
              h.h2.class(heading).children("Your library is on your computer"),
              h.p.children(
                "PISCO serves it there, with the apps you installed and the ones you built. Run ",
                h.code("pisco serve"),
                " and open ",
                h.code("127.0.0.1:7472/library"),
                ", or open PISCO Play for your games.",
              ),
              h.div
                .class(row)
                .children(h.a.class(button("primary")).attr("href", StoreRoute.Get.href()).children("Get PISCO")),
            ),
        ),
      Here: ({ apps, space, jobs }) => {
        const now = building(jobs);
        const games = apps.filter((app) => catalogueOf(app)?.type === "game");
        const others = apps.filter((app) => catalogueOf(app)?.type !== "game");
        const bytes = apps.reduce((sum, app) => sum + (app.bytes ?? 0), 0);

        return root.children(
          head(
            `${apps.length} ${apps.length === 1 ? "app" : "apps"}, ${mb(bytes)}. Served by PISCO from this computer: they run without the internet.`,
          ),
          h.div.class("grid grid-cols-[15rem_1fr] items-start gap-8 max-desk:grid-cols-1").children(
            // On a phone, the side is a row that scrolls, without its label.
            h.nav
              .class("sticky top-20 grid gap-1 max-desk:static max-desk:grid-flow-col max-desk:overflow-x-auto")
              .attr("aria-label", "Library")
              .children(
                h.a
                  .class(SIDE_LINK)
                  .attrs({ href: "#apps", "aria-current": "page" })
                  .children("Apps ", h.span.class(num, muted).children(`${apps.length}`)),
                h.a
                  .class(SIDE_LINK)
                  .attr("href", "#building")
                  .children("Building ", h.span.class(num, muted).children(`${now.length}`)),
                h.span.class(label, "px-[0.6rem] pt-4 pb-1 max-desk:hidden").children("On this computer"),
                Storage(space),
              ),
            h.div(
              DropZone,
              now.length > 0 && [
                h.h2.class(GROUP).attr("id", "building").children(h.span.class(heading).children("Building")),
                h.div.class(LIST).children(Building(now, apps)),
              ],
              apps.length === 0 &&
                h.p.class(muted).children("Nothing is installed yet. Find an app, or drop an installer above."),
              games.length > 0 && [
                h.h2.class(GROUP).attr("id", "apps").children(h.span.class(heading).children("Games")),
                h.div.class(LIST).children(games.map(Row)),
              ],
              others.length > 0 && [
                h.h2
                  .class(GROUP)
                  .children(
                    h.span.class(heading).children("Programs"),
                    h.span.class(small, muted).children("they print; they run here or in a terminal"),
                  ),
                h.div.class(LIST).children(others.map(Row)),
              ],
            ),
          ),
        );
      },
    });
  },
});

// ---- On the web: the apps built in this browser (S6) ----
// Above the card that says where the computer's library is: each app built in a tab, with Play and Remove, and the
// space the builder keeps, with a way to free the compiler's part. Nothing, where the builder keeps nothing or this
// browser cannot build.

const Kept = UiSchema.TaggedEnum({
  Asking: {},
  None: {},
  Here: { apps: Schema.Array(BuiltApp), space: TabSpace },
});

// An app built here is one version of it: the player's that plays it.
const Which = Schema.Struct({ app: Schema.String, version: Schema.String });

export const BuiltHereMessage = UiSchema.TaggedEnum({
  ReadBuilt: { apps: Schema.Array(BuiltApp), space: TabSpace },
  FoundNothingBuilt: {},
  ClickedRemove: { which: Which },
  ClickedKeep: {},
  ClickedSure: { which: Which },
  ClickedFree: {},
  // What was given back, or why nothing was.
  EndedRemove: { name: Schema.String, bytes: Schema.Number },
  EndedFree: {},
  FailedRemove: { message: Schema.String },
});

// What this browser keeps: read when the page shows it, and again after a removal (`read` counts them).
export const ReadBuiltHere = Mount.make("ReadBuiltHere", { args: { read: Schema.Number } }, (_: HTMLElement) =>
  Effect.gen(function* () {
    const tab = yield* TabBuild;

    if (!(yield* tab.supported)) {
      return BuiltHereMessage.FoundNothingBuilt();
    }

    const [apps, space] = yield* Effect.all([tab.built, tab.space]);

    return BuiltHereMessage.ReadBuilt({ apps, space });
  }).pipe(Effect.orElseSucceed(() => BuiltHereMessage.FoundNothingBuilt())),
);

// Not while a build runs in this browser: TabBuild says so.
export class RemoveBuilt extends Command.Service<RemoveBuilt>()("store/library/RemoveBuilt", {
  args: { which: Which, name: Schema.String },
  success: BuiltHereMessage,
}) {
  static readonly layer = this.toLayer(
    Effect.map(
      TabBuild,
      (tab) =>
        ({ which, name }) =>
          tab.remove(which).pipe(
            Effect.match({
              onSuccess: (bytes) => BuiltHereMessage.EndedRemove({ name, bytes }),
              onFailure: (error) => BuiltHereMessage.FailedRemove({ message: error.message }),
            }),
          ),
    ),
  );
}

export class FreeCompiler extends Command.Service<FreeCompiler>()("store/library/FreeCompiler", {
  success: BuiltHereMessage,
}) {
  static readonly layer = this.toLayer(
    Effect.map(
      TabBuild,
      (tab) => () =>
        tab.free.pipe(
          Effect.match({
            onSuccess: () => BuiltHereMessage.EndedFree(),
            onFailure: (error) => BuiltHereMessage.FailedRemove({ message: error.message }),
          }),
        ),
    ),
  );
}

const same = (a: typeof Which.Type | null, b: typeof Which.Type) =>
  a !== null && a.app === b.app && a.version === b.version;

export const BuiltHereNoDeps = Html.component({
  name: "BuiltHere",
  model: Schema.Struct({
    kept: Kept,
    removing: Schema.NullOr(Which),
    read: Schema.Number,
    // What the last removal said: what it gave back, or why it did not.
    said: Schema.NullOr(Schema.Struct({ text: Schema.String, alert: Schema.Boolean })),
  }),
  message: BuiltHereMessage,
  queries: { apps: { query: ReadApps, args: () => ({}) } },
  restore: false,
}).make({
  init: () => ({ kept: Kept.Asking(), removing: null, read: 0, said: null }),
  update: ($, message) => {
    const again = (said: { text: string; alert: boolean }) =>
      $.evolve({ said, kept: Kept.Asking(), read: $.model.read + 1 });

    const title = (app: string) =>
      (AsyncResult.isSuccess($.queries.apps) ? $.queries.apps.value : []).find((a) => a.name === app)?.title ?? app;

    return BuiltHereMessage.match(message, {
      ReadBuilt: ({ apps, space }) =>
        $.evolve({
          kept:
            apps.length === 0 && space.apps + space.compiler + space.cache + space.inputs === 0
              ? Kept.None()
              : Kept.Here({ apps, space }),
        }),
      FoundNothingBuilt: () => $.evolve({ kept: Kept.None() }),
      ClickedRemove: ({ which }) => $.evolve({ removing: which, said: null }),
      ClickedKeep: () => $.evolve({ removing: null }),
      ClickedSure: ({ which }) => $.evolve({ removing: null }).run(RemoveBuilt.make({ which, name: title(which.app) })),
      ClickedFree: () => $.evolve({ said: null }).run(FreeCompiler.make()),
      EndedRemove: ({ name, bytes }) =>
        again({ text: `${name} is removed: ${fileSize(bytes)} given back. Its saves are kept.`, alert: false }),
      EndedFree: () =>
        again({
          text: "The compiler and its cache are removed. The next build fetches the compiler again.",
          alert: false,
        }),
      FailedRemove: ({ message: why }) => $.evolve({ said: { text: why, alert: true } }),
    });
  },
  view: (h, model) => {
    const catalogue = AsyncResult.isSuccess(h.queries.apps) ? h.queries.apps.value : [];
    const root = Kept.is("Asking")(model.kept) ? h.section.onMount(ReadBuiltHere({ read: model.read })) : h.section;

    const Row = (built: BuiltApp) => {
      const entry = catalogue.find((app) => app.name === built.app) ?? null;
      const name = entry?.title ?? built.app;
      const verb = entry === null ? "Run" : verbOf(entry);
      const which = { app: built.app, version: built.version };

      return h.div
        .key(`${built.app}/${built.version}`)
        .class(ITEM)
        .children(
          entry === null
            ? TitleCard(h, name, { corners: "sm", compact: true })
            : Poster(h, entry, { corners: "sm", compact: true }),
          h.div(
            h.div.class(ITEM_NAME).children(name),
            h.div
              .class(ITEM_META)
              .children(
                entry !== null && SystemDot(h, entry),
                h.span.class(num).children(fileSize(built.bytes)),
                h.span("built in this browser"),
              ),
          ),
          same(model.removing, which)
            ? h.div
                .class(row)
                .attrs({ role: "group", "aria-label": `Remove ${name}?` })
                .children(
                  h.span.class(small).children(`Remove it? It gives back ${fileSize(built.own)}; its saves are kept.`),
                  h.button
                    .class(button("primary"))
                    .attr("type", "button")
                    .on("click", BuiltHereMessage.ClickedSure({ which }))
                    .children("Remove"),
                  h.button
                    .class(button())
                    .attr("type", "button")
                    .on("click", BuiltHereMessage.ClickedKeep())
                    .children("Keep"),
                )
            : h.div.class(row).children(
                h.a
                  .class(button("primary"))
                  .attrs({ href: built.play, rel: "external", "aria-label": `${verb} ${name}` })
                  .children(verb),
                h.button
                  .class(button("quiet"))
                  .attrs({ type: "button", "aria-label": `Remove ${name}` })
                  .on("click", BuiltHereMessage.ClickedRemove({ which }))
                  .children("Remove"),
              ),
        );
    };

    const said =
      model.said !== null &&
      h.p
        .key("said")
        .class(small, "mt-3")
        .attr("role", model.said.alert ? "alert" : "status")
        .children(model.said.text);

    return root.class("mb-8 empty:hidden").children(
      Kept.match(model.kept, {
        Asking: () => (model.said === null ? null : said),
        None: () => said,
        Here: ({ apps, space }) => {
          const total = space.apps + space.compiler + space.cache + space.inputs;

          return [
            h.h2
              .key("head")
              .class(GROUP)
              .children(
                h.span.class(heading).children("Built in this browser"),
                h.span.class(small, muted).children("kept by this browser, for this site"),
              ),
            apps.length > 0
              ? h.div.key("list").class(LIST).children(apps.map(Row))
              : h.p.key("none").class(small, muted).children("No app is built in this browser now."),
            h.p
              .key("space")
              .class(small, muted, "mt-3")
              .children(
                `This browser keeps ${fileSize(total)} for building here: the apps ${fileSize(space.apps)}, the compiler ${fileSize(space.compiler)}, what a build keeps to go faster ${fileSize(space.cache)}, your files ${fileSize(space.inputs)}.`,
              ),
            space.compiler + space.cache > 0 &&
              h.div
                .key("free")
                .class(row, "mt-3")
                .children(
                  h.button
                    .class(button())
                    .attr("type", "button")
                    .on("click", BuiltHereMessage.ClickedFree())
                    .children(`Free ${fileSize(space.compiler + space.cache)}: the compiler and its cache`),
                  h.span.class(small, muted).children("The apps stay. The next build fetches the compiler again."),
                ),
            said,
          ];
        },
      }),
    );
  },
});

export const BuiltHere = BuiltHereNoDeps.pipe(
  Component.provide(Layer.mergeAll(RemoveBuilt.layer, FreeCompiler.layer, ReadApps.layer)),
);

// PISCO on this computer is the page's own origin (its server serves this page): no address to give.
export const LibraryPage = LibraryPageNoDeps.pipe(
  Component.provide(
    Layer.mergeAll(SendInstaller.layer, RemoveApp.layer).pipe(
      Layer.provideMerge(Local.layerHttp()),
      Layer.provide(FetchHttpClient.layer),
    ),
  ),
);
