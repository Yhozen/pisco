// SPDX-License-Identifier: GPL-2.0-or-later
// "Do you have the file?", as docs/design/store/check.html draws it. The file is read in this tab, in a worker; what is
// kept of it is its name, its size and its fingerprint, and nothing of it is sent.
import { Schema } from "effect";
import { AsyncResult } from "effect/reactivity";
import { Command, Component, Mount, UiSchema } from "effect/ui";
import { Html, HtmlCommand, HtmlFiles } from "effect/ui/html";
import { Progress } from "effect/ui/kit";
import type { CatalogueApp } from "../catalogue/app.ts";
import { lastRead, ReadApps } from "../catalogue/Catalogue.ts";
import { aboutMinutes, fileSize, kindOf, sentence } from "../catalogue/words.ts";
import { DropIcon } from "../components/icons.ts";
import { Poster } from "../components/Poster.ts";
import { InTab } from "../local/InTab.ts";
import { Drag, FollowDrag, PersonsFile, ReadFile } from "../file/browser.ts";
import { Reading } from "../file/fingerprint.ts";
import type { Known } from "../file/recognise.ts";
import { knownFiles, recognise } from "../file/recognise.ts";
import { StoreRoute } from "../routes.ts";
import { arrive, button, label, lede, muted, num, row, small, title } from "../ui/style.ts";
import { Unreadable } from "./NotHere.ts";

const named = { name: Schema.String, size: Schema.Number };

const Checking = UiSchema.TaggedEnum({
  Waiting: {},
  TooMany: {},
  // The file itself goes along, for a build in this tab (InTab keeps it in this browser).
  Reading: { ...named, file: PersonsFile, percent: Schema.Number },
  Read: { ...named, file: PersonsFile, hex: Schema.String },
  Failed: named,
});

type ReadOf = Parameters<typeof Checking.Read>[0];

export const CheckPageMessage = UiSchema.TaggedEnum({
  ClickedChoose: {},
  ClickedAgain: {},
  ChoseFiles: { files: Schema.Array(PersonsFile) },
  Dragged: { drag: Drag },
  HeardReading: { reading: Reading },
});

const ChooseButton = Html.ref("ChooseButton", "button");

const fullTitle = ({ subtitle, title }: CatalogueApp, between: string): string =>
  subtitle === null ? title : `${title}${between}${subtitle}`;

const giver = (app: CatalogueApp): string => app.publisher ?? app.maker;

// A file's name is the person's, and can be one long word.
const mono = <M>(h: Html.H<M>, text: string) => h.span.class(num, "wrap-anywhere").children(text);

// An answer: a card with the app's poster beside what is known (a file nobody knows has no poster; a phone puts it
// above, smaller).
const RESULT = `grid grid-cols-[7.5rem_1fr] items-start gap-4 rounded-lg border border-rule bg-surface p-4 data-[match=no]:grid-cols-1 data-[match=reading]:grid-cols-1 max-[36rem]:grid-cols-[minmax(0,1fr)] ${arrive}`;

const RESULT_POSTER = "max-[36rem]:max-w-48";

// Its words, one below the other (spaced by margins, as the mock's .stack).
const ANSWER = "[&>*+*]:mt-4";

const ANSWER_TITLE = "text-lg/[1.3] font-semibold tracking-[-0.01em]";

const ANSWER_TEXT = "text-sm/[1.55] text-ink-2";

// The file's fingerprint; the one PISCO expects in green.
const HASH = `${num} text-sm/[1.4] text-ink-2 wrap-anywhere [&_b]:font-medium [&_b]:text-level-plays`;

// What happens next, numbered.
const NEXT = "grid gap-[0.4rem] text-sm/[1.55] [counter-reset:n]";

const NEXT_ITEM =
  "grid grid-cols-[1.4rem_1fr] before:font-mono before:text-xs/[1.6] before:font-medium before:tracking-normal before:text-muted before:content-[counter(n)] before:[counter-increment:n]";

// A public page that the person still has to send: the address carries what the words beside it say, and no more.
const askFor = ({ hex, name, size }: ReadOf): string =>
  `https://github.com/Yhozen/pisco/issues/new?${new URLSearchParams({
    title: `An app: ${name}`,
    body: `File: ${name}\nSize: ${size} bytes\nsha256: ${hex}\nWhat it is: `,
  })}`;

const Yes = <M>(h: Html.H<M>, { app, input }: Known, { file, hex, size }: ReadOf) => {
  const free = kindOf(app) === "free";
  const others = app.inputs.filter(({ how, id }) => how === "yours" && id !== input.id);

  return h.article
    .key("yes")
    .class(RESULT)
    .attr("data-match", "yes")
    .children(
      Poster(h, app, { corners: "sm", class: RESULT_POSTER }),
      h.div.class(ANSWER).children(
        h.h2
          .class(ANSWER_TITLE)
          .children(`This is ${fullTitle(app, ": ")}${app.year === null ? "" : `, ${app.year}`}.`),
        h.p
          .class(ANSWER_TEXT)
          .children(
            free ? `It is the file ${giver(app)} gives away: ` : "It is the copy PISCO expects: ",
            mono(h, input.file),
            `, ${fileSize(size)}, the same file to the last byte.`,
          ),
        h.p.class(HASH).children("fingerprint ", h.b(hex)),
        kindOf(app) === "later"
          ? h.p.class(ANSWER_TEXT).children("It runs, but only from PISCO’s source code for now.")
          : h.ol
              .class(NEXT)
              .attr("role", "list")
              .children(
                others.map(({ file, id }) =>
                  h.li
                    .key(id)
                    .class(NEXT_ITEM)
                    .children(
                      h.span(
                        "It also needs ",
                        mono(h, file),
                        `. ${sentence(app.get?.[id]?.how ?? "You give it to PISCO too")}`,
                      ),
                    ),
                ),
                h.li
                  .key("build")
                  .class(NEXT_ITEM)
                  .children(
                    h.span(
                      `PISCO builds ${app.title} on your computer${app.build === null ? "" : `: ${aboutMinutes(app.build.seconds)}`}, once.`,
                    ),
                  ),
                h.li.key("then").class(NEXT_ITEM).children(h.span("Once it is built, it does not need the file.")),
              ),
        h.div.class(row).children(
          kindOf(app) !== "later" &&
            h.a
              .class(button("power"))
              .attr("href", StoreRoute.Get.href({ search: { app: app.name } }))
              .children("Get PISCO to build it"),
          h.a
            .class(button())
            .attr("href", StoreRoute.App.href({ params: { name: app.name } }))
            .children(`See ${app.title}’s page`),
        ),
        // Or with nothing installed: this browser builds it (S6), for an app the builder in the page builds.
        app.in_tab === true && InTab(h, { key: "in-tab", props: { app: app.name, file: { file, sha256: hex } } }),
      ),
    );
};

export const CheckPageNoDeps = Html.component({
  name: "CheckPage",
  model: Schema.Struct({ checking: Checking, over: Schema.Boolean }),
  message: CheckPageMessage,
  queries: { apps: { query: ReadApps, args: () => ({}) } },
  // A file half read cannot be taken up again when a person comes back to the page.
  restore: false,
}).make({
  init: () => ({ checking: Checking.Waiting(), over: false }),
  update: ($, message) => {
    const { checking } = $.model;

    const take = (files: ReadonlyArray<File>) => {
      const [file, ...more] = files;

      if (file === undefined) {
        return $.evolve({ over: false });
      }

      if (more.length > 0) {
        return $.evolve({ over: false, checking: Checking.TooMany() }).run(Command.interrupt(ReadFile));
      }

      return $.evolve({
        over: false,
        checking: Checking.Reading({ name: file.name, size: file.size, file, percent: 0 }),
      }).run(ReadFile.make({ file }).pipe(Command.map((reading) => CheckPageMessage.HeardReading({ reading }))));
    };

    return CheckPageMessage.match(message, {
      ClickedChoose: () => $.run(HtmlFiles.pick(({ files }) => CheckPageMessage.ChoseFiles({ files }))),
      ChoseFiles: ({ files }) => take(files),
      Dragged: ({ drag }) =>
        Drag.match(drag, {
          Entered: () => $.evolve({ over: true }),
          Left: () => $.evolve({ over: false }),
          Dropped: ({ files }) => take(files),
        }),
      // The button that was clicked goes with the answer.
      ClickedAgain: () =>
        $.evolve({ checking: Checking.Waiting() }).run(
          HtmlCommand.Focus.make({ ref: ChooseButton }).pipe(Command.asNoop),
        ),
      HeardReading: ({ reading }) => {
        if (!Checking.is("Reading")(checking)) {
          return $;
        }

        const { file, name, size } = checking;

        return $.evolve({
          checking: Reading.match(reading, {
            Read: ({ percent }) => Checking.Reading({ name, size, file, percent }),
            Done: ({ hex }) => Checking.Read({ name, size, file, hex }),
            Failed: () => Checking.Failed({ name, size }),
          }),
        });
      },
    });
  },
  view: (h, { checking, over }) => {
    const again = h.button
      .class(button())
      .attr("type", "button")
      .on("click", CheckPageMessage.ClickedAgain())
      .children("Try another file");

    const near = ({ app, input, sha256 }: Known, { hex, name, size }: ReadOf) => {
      const page = app.get?.[input.id]?.page ?? null;
      const expected = input.size === null ? null : fileSize(input.size);

      return h.article
        .key("near")
        .class(RESULT)
        .attr("data-match", "near")
        .children(
          Poster(h, app, { corners: "sm", class: RESULT_POSTER }),
          h.div.class(ANSWER).children(
            h.h2.class(ANSWER_TITLE).children(`This looks like ${app.title}’s file, but it is not the same file.`),
            h.p.class(ANSWER_TEXT).children(
              "It has the name ",
              mono(h, name),
              ", and other contents",
              // Two sizes that read the same would explain nothing.
              expected !== null && expected !== fileSize(size)
                ? `: ${fileSize(size)}, where the file PISCO knows is ${expected}`
                : "",
              ". It may be another version, or a download that did not finish.",
            ),
            h.p.class(HASH).children(`fingerprint ${hex}`, h.br, `expected ${sha256.join(", or ")}`),
            h.div.class(row).children(
              page !== null &&
                h.a
                  .class(button("primary"))
                  .attr("href", page)
                  .children(
                    kindOf(app) === "free" ? `Download it again from ${giver(app)}` : `See ${new URL(page).hostname}`,
                  ),
              again,
            ),
          ),
        );
    };

    const no = (file: ReadOf) =>
      h.article
        .key("no")
        .class(RESULT)
        .attr("data-match", "no")
        .children(
          h.div
            .class(ANSWER)
            .children(
              h.h2.class(ANSWER_TITLE).children("PISCO does not know this file yet."),
              h.p
                .class(ANSWER_TEXT)
                .children(
                  mono(h, file.name),
                  `, ${fileSize(file.size)}, is not the file of any app in the catalogue. If you think PISCO should run it, you can ask: it opens a public page on GitHub with the file’s name, size and fingerprint, and you say what it is. The file itself stays with you.`,
                ),
              h.p.class(HASH).children(`fingerprint ${file.hex}`),
              h.div
                .class(row)
                .children(h.a.class(button("primary")).attr("href", askFor(file)).children("Ask for it"), again),
            ),
        );

    const trouble = (head: string, what: string) =>
      h.article
        .key("trouble")
        .class(RESULT)
        .attr("data-match", "no")
        .children(
          h.div
            .class(ANSWER)
            .children(
              h.h2.class(ANSWER_TITLE).children(head),
              h.p.class(ANSWER_TEXT).children(what),
              h.div.class(row).children(again),
            ),
        );

    const answer = (file: ReadOf) =>
      AsyncResult.match(lastRead(h.queries.apps), {
        onInitial: () => h.p.children("Reading the catalogue…"),
        onFailure: () => Unreadable(h),
        onSuccess: ({ value }) => {
          const found = recognise(knownFiles(value), file);

          switch (found.match) {
            case "yes":
              return Yes(h, found.known, file);
            case "near":
              return near(found.known, file);
            case "no":
              return no(file);
          }
        },
      });

    const known = AsyncResult.match(lastRead(h.queries.apps), {
      onInitial: () => null,
      onFailure: () => Unreadable(h),
      onSuccess: ({ value }) =>
        h.ul
          .class("grid text-sm/[1.55]")
          .attr("role", "list")
          .children(
            knownFiles(value).map(({ app, input }) =>
              h.li
                .key(`${app.name}/${input.id}`)
                .class("grid gap-[0.15rem] border-t border-rule py-[0.7rem]")
                .children(
                  h.a.attr("href", StoreRoute.App.href({ params: { name: app.name } })).children(fullTitle(app, ", ")),
                  h.span
                    .class(num, "text-xs/[1.55] text-muted wrap-anywhere")
                    .children(`${input.file}${input.size === null ? "" : ` · ${fileSize(input.size)}`}`),
                ),
            ),
          ),
    });

    return h.div
      .class(
        "grid grid-cols-[minmax(0,1fr)_22rem] items-start gap-12 py-8 max-[60rem]:grid-cols-[minmax(0,1fr)] max-[60rem]:gap-8",
      )
      .children(
        h.div.class("grid gap-6").children(
          h.header
            .class(ANSWER)
            .children(
              h.h1.class(title).children("Do you have the file?"),
              h.p
                .class(lede)
                .children(
                  "Drop an installer, a zip or a cartridge dump. PISCO tells you whether it knows it, and what happens next. The file is read here, in this tab. It is never sent anywhere.",
                ),
            ),
          h.div
            .class(
              "relative grid place-items-center gap-3 rounded-lg border-[1.5px] border-dashed border-rule-strong bg-surface px-6 py-12 text-center transition-[border-color,background-color,scale] duration-(--t-fast) ease-out data-drag-over:scale-[1.005] data-drag-over:border-power data-drag-over:bg-[color-mix(in_oklab,var(--color-power)_5%,var(--color-surface))]",
            )
            .attrs({ "data-drag-over": over ? "" : undefined, role: "group", "aria-label": "Check a file" })
            .onMount(FollowDrag().pipe(Mount.map((drag) => CheckPageMessage.Dragged({ drag }))))
            .children(
              DropIcon(h),
              h.span
                .class("text-lg/[1.3] font-semibold tracking-[-0.01em]")
                .children("Drop the file anywhere on this page"),
              h.button
                .ref(ChooseButton)
                .class(button("primary"))
                .attrs({ type: "button", "aria-describedby": "drop-note" })
                .on("click", CheckPageMessage.ClickedChoose())
                .children("Choose a file"),
              h.span
                .class(small, muted)
                .attr("id", "drop-note")
                .children(
                  "Up to a few gigabytes. Nothing is uploaded: the check is a fingerprint computed on your computer.",
                ),
            ),
          Checking.is("Reading")(checking) &&
            Progress(h, {
              key: "reading",
              props: { value: checking.percent, valueText: `${fileSize(checking.size)} · ${checking.percent}%` },
              view: (progress) =>
                h.div
                  .class(RESULT)
                  .attr("data-match", "reading")
                  .children(
                    progress
                      .root(h.div.class("group/progress grid gap-2"))
                      .children(
                        h.div
                          .class("flex justify-between gap-3 text-sm")
                          .children(
                            progress.label(h.span).children("Reading ", mono(h, checking.name)),
                            progress.value(h.span.class(num)),
                          ),
                        progress
                          .track(
                            h.div.class(
                              "relative h-1 overflow-hidden rounded-[2px] bg-[color-mix(in_oklab,currentColor_15%,transparent)]",
                            ),
                          )
                          .children(
                            progress.indicator(
                              h.div.class(
                                "absolute inset-y-0 left-0 rounded-[inherit] bg-power transition-[width] duration-300 ease-linear group-data-complete/progress:bg-level-plays",
                              ),
                            ),
                          ),
                      ),
                  ),
            }),
          // Only the answer is announced: the bar's hundredths would be read one by one.
          h.div
            .key("answer")
            .attr("aria-live", "polite")
            .children(
              Checking.match(checking, {
                Waiting: () => null,
                Reading: () => null,
                TooMany: () =>
                  trouble("One file at a time.", "Drop only the installer, the zip or the cartridge dump."),
                Read: answer,
                Failed: ({ name }) =>
                  trouble(
                    "This could not be read.",
                    `${name} may be a folder, or a file that was moved or changed after you chose it. A folder cannot be checked here.`,
                  ),
              }),
            ),
        ),
        h.aside
          .class(ANSWER)
          .attr("aria-labelledby", "known-files")
          .children(
            h.h2.attr("id", "known-files").class(label).children("Files PISCO knows"),
            known,
            h.p
              .class(small, muted)
              .children(
                "PISCO knows the file an app is built from by its fingerprint. A file with another fingerprint is another file, even with the same name.",
              ),
          ),
      );
  },
});

export const CheckPage = CheckPageNoDeps.pipe(Component.provide(ReadApps.layer));
