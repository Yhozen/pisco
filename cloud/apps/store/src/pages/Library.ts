// SPDX-License-Identifier: GPL-2.0-or-later
// Your library (S5, docs/design/store/library.html): the store on a person's computer, served by PISCO. What is
// installed, what is building, what PISCO keeps on this computer, and an installer dropped here to build it. Read from
// PISCO every two seconds while the page is open, so a build started elsewhere shows up. On the web this address is
// the site's, and says where the library is.
import { Effect, Layer, Option, Schedule, Schema, Stream } from "effect";
import { FetchHttpClient } from "effect/http";
import { Command, Component, Mount, Router, UiSchema } from "effect/ui";
import { Html, HtmlFiles } from "effect/ui/html";
import type { LocalError } from "@pisco-cloud/local/Local";
import { InstalledApp, Job, Local, LocalUnreachable, Space } from "@pisco-cloud/local/Local";
import { CatalogueApp } from "../catalogue/app.ts";
import { fileSize, mb, verbOf } from "../catalogue/words.ts";
import { DropIcon } from "../components/icons.ts";
import { SystemDot } from "../components/marks.ts";
import { Poster } from "../components/Poster.ts";
import { Drag, FollowDrag, PersonsFile } from "../file/browser.ts";
import { StoreRoute } from "../routes.ts";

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
  ["apps", "Apps", "var(--power)"],
  ["compiler", "The compiler", "var(--kind-free)"],
  ["cache", "Its cache", "var(--kind-yours)"],
  ["inputs", "Your installers", "var(--level-plays)"],
  ["saves", "Saves", "var(--level-starts)"],
] as const;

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
      h.header.class("lib-head").children(
        h.div
          .class("stack")
          .style({ gap: "var(--s-2)" })
          .children(
            h.h1.class("t-title").children("Your library"),
            summary !== null && h.p.class("t-small", "muted").children(summary),
          ),
        h.div
          .class("row")
          .children(h.a.class("button").attr("href", StoreRoute.Apps.href()).children("Find more apps")),
      );

    const DropZone = h.div
      .class("lib-drop")
      .attrs({ "data-drag-over": model.over ? "" : undefined, role: "group", "aria-label": "Build an installer" })
      .onMount(FollowDrag().pipe(Mount.map((drag) => LibraryMessage.Dragged({ drag }))))
      .children(
        DropIcon(h),
        Drop.match(model.drop, {
          Waiting: () =>
            h.span(
              "Drop an installer here to build it, or ",
              h.button
                .class("link")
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
        .class("lib-item")
        .children(
          entry === null
            ? h.div.class("poster", "poster--title").children(h.span.class("poster__name").children(title))
            : Poster(h, entry),
          h.div(
            h.div.class("lib-item__name").children(title),
            h.div
              .class("lib-item__meta")
              .children(
                entry !== null && SystemDot(h, entry),
                app.bytes !== undefined && h.span.class("num").children(mb(app.bytes)),
                h.span(app.source === "built" ? "built here" : "from the catalogue"),
                app.saves === true && h.span("its saves are on this computer"),
              ),
          ),
          sure
            ? h.div
                .class("row")
                .attrs({ role: "group", "aria-label": `Remove ${title}?` })
                .children(
                  h.span
                    .class("t-small")
                    .children(app.saves === true ? "Remove it? Its saves are kept." : "Remove it?"),
                  h.button
                    .class("button", "button--primary")
                    .attr("type", "button")
                    .on("click", LibraryMessage.ClickedSure({ name: app.name }))
                    .children("Remove"),
                  h.button
                    .class("button")
                    .attr("type", "button")
                    .on("click", LibraryMessage.ClickedKeep())
                    .children("Keep"),
                )
            : h.div.class("row").children(
                app.play !== undefined &&
                  app.play !== null &&
                  h.a
                    .class("button", "button--primary")
                    .attrs({ href: app.play, rel: "external", "aria-label": `${verb} ${title}` })
                    .children(verb),
                h.button
                  .class("button", "button--quiet")
                  .attrs({ type: "button", "aria-label": `Remove ${title}` })
                  .on("click", LibraryMessage.ClickedRemove({ name: app.name }))
                  .children("Remove"),
              ),
        );
    };

    const Storage = (space: Space) => {
      const total = PARTS.reduce((sum, [key]) => sum + space[key], 0);

      return h.div.class("storage").children(
        h.b(mb(total)),
        h.div
          .class("storage__bar")
          .attr("aria-hidden", "true")
          .children(
            PARTS.map(([key, , colour]) =>
              h.i.key(key).style({ width: `${total === 0 ? 0 : (space[key] / total) * 100}%`, background: colour }),
            ),
          ),
        h.dl.children(
          PARTS.flatMap(([key, label, colour]) => [
            h.dt.key(`${key}-mark`).style({ background: colour }),
            h.dd.key(`${key}-name`).children(label),
            h.dd.key(`${key}-size`).class("num").children(mb(space[key])),
          ]),
        ),
        h.p.class("t-small", "muted").children("All of it is in ", h.span.class("mono").children(space.home), "."),
      );
    };

    const Building = (jobs: ReadonlyArray<Job>, apps: ReadonlyArray<InstalledApp>) =>
      jobs.map((job) =>
        h.div
          .key(job.id)
          .class("lib-item")
          .children(
            h.div.class("poster", "poster--title").children(h.span.class("poster__name").children(job.app)),
            h.div(
              h.div.class("lib-item__name").children(nameOf(job.app, apps)),
              h.div
                .class("lib-item__meta")
                .children(h.span(job.state === "queued" ? "Waiting for the build before it" : "Building")),
            ),
            h.div.class("row").children(
              h.a
                .class("button")
                .attr("href", StoreRoute.Build.href({ search: { job: job.id, app: job.app } }))
                .children("Watch"),
            ),
          ),
      );

    // Away, nothing more is asked: the site has no library.
    const root = Shelf.is("Away")(model.shelf) ? h.div : h.div.onMount(ReadShelf());

    return Shelf.match(model.shelf, {
      Asking: () => root.children(head(null), h.p.class("muted").children("Asking PISCO what is on this computer…")),
      Away: () =>
        root.children(
          head(null),
          h.div
            .class("done-card")
            .children(
              h.h2.class("t-heading").children("Your library is on your computer"),
              h.p.children(
                "PISCO serves it there, with the apps you installed and the ones you built. Start it with ",
                h.code("pisco open"),
                ", or open PISCO Play.",
              ),
              h.div
                .class("row")
                .children(
                  h.a.class("button", "button--primary").attr("href", StoreRoute.Get.href()).children("Get PISCO"),
                ),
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
          h.div.class("library").children(
            h.nav
              .class("library__side")
              .attr("aria-label", "Library")
              .children(
                h.a
                  .attrs({ href: "#apps", "aria-current": "page" })
                  .children("Apps ", h.span.class("num", "muted").children(`${apps.length}`)),
                h.a
                  .attr("href", "#building")
                  .children("Building ", h.span.class("num", "muted").children(`${now.length}`)),
                h.span.class("t-label").children("On this computer"),
                Storage(space),
              ),
            h.div(
              DropZone,
              now.length > 0 && [
                h.h2.class("lib-group").attr("id", "building").children(h.span.class("t-heading").children("Building")),
                h.div.class("lib-list").children(Building(now, apps)),
              ],
              apps.length === 0 &&
                h.p.class("muted").children("Nothing is installed yet. Find an app, or drop an installer above."),
              games.length > 0 && [
                h.h2.class("lib-group").attr("id", "apps").children(h.span.class("t-heading").children("Games")),
                h.div.class("lib-list").children(games.map(Row)),
              ],
              others.length > 0 && [
                h.h2
                  .class("lib-group")
                  .children(
                    h.span.class("t-heading").children("Programs"),
                    h.span.class("t-small", "muted").children("they print; they run here or in a terminal"),
                  ),
                h.div.class("lib-list").children(others.map(Row)),
              ],
            ),
          ),
        );
      },
    });
  },
});

// PISCO on this computer is the page's own origin (its server serves this page): no address to give.
export const LibraryPage = LibraryPageNoDeps.pipe(
  Component.provide(
    Layer.mergeAll(SendInstaller.layer, RemoveApp.layer).pipe(
      Layer.provideMerge(Local.layerHttp()),
      Layer.provide(FetchHttpClient.layer),
    ),
  ),
);
