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
import { Drag, FollowDrag, PersonsFile, ReadFile } from "../file/browser.ts";
import { Reading } from "../file/fingerprint.ts";
import type { Known } from "../file/recognise.ts";
import { knownFiles, recognise } from "../file/recognise.ts";
import { StoreRoute } from "../routes.ts";
import { Unreadable } from "./NotHere.ts";

const named = { name: Schema.String, size: Schema.Number };

const Checking = UiSchema.TaggedEnum({
  Waiting: {},
  TooMany: {},
  Reading: { ...named, percent: Schema.Number },
  Read: { ...named, hex: Schema.String },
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

const mono = <M>(h: Html.H<M>, text: string) => h.span.class("mono").children(text);

// A public page that the person still has to send: the address carries what the words beside it say, and no more.
const askFor = ({ hex, name, size }: ReadOf): string =>
  `https://github.com/Yhozen/pisco/issues/new?${new URLSearchParams({
    title: `An app: ${name}`,
    body: `File: ${name}\nSize: ${size} bytes\nsha256: ${hex}\nWhat it is: `,
  })}`;

const Yes = <M>(h: Html.H<M>, { app, input }: Known, { hex, size }: ReadOf) => {
  const free = kindOf(app) === "free";
  const others = app.inputs.filter(({ how, id }) => how === "yours" && id !== input.id);

  return h.article
    .key("yes")
    .class("result")
    .attr("data-match", "yes")
    .children(
      Poster(h, app),
      h.div.class("stack").children(
        h.h2(`This is ${fullTitle(app, ": ")}${app.year === null ? "" : `, ${app.year}`}.`),
        h.p(
          free ? `It is the file ${giver(app)} gives away: ` : "It is the copy PISCO expects: ",
          mono(h, input.file),
          `, ${fileSize(size)}, the same file to the last byte.`,
        ),
        h.p.class("hash").children("fingerprint ", h.b(hex)),
        kindOf(app) === "later"
          ? h.p("It runs, but only from PISCO’s source code for now.")
          : h.ol
              .class("next")
              .attr("role", "list")
              .children(
                others.map(({ file, id }) =>
                  h.li
                    .key(id)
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
                  .children(
                    h.span(
                      `PISCO builds ${app.title} on your computer${app.build === null ? "" : `: ${aboutMinutes(app.build.seconds)}`}, once.`,
                    ),
                  ),
                h.li.key("then").children(h.span("Once it is built, it does not need the file.")),
              ),
        h.div.class("row").children(
          kindOf(app) !== "later" &&
            h.a
              .class("button", "button--power")
              .attr("href", StoreRoute.Get.href({ search: { app: app.name } }))
              .children("Get PISCO to build it"),
          h.a
            .class("button")
            .attr("href", StoreRoute.App.href({ params: { name: app.name } }))
            .children(`See ${app.title}’s page`),
        ),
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
        checking: Checking.Reading({ name: file.name, size: file.size, percent: 0 }),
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

        const { name, size } = checking;

        return $.evolve({
          checking: Reading.match(reading, {
            Read: ({ percent }) => Checking.Reading({ name, size, percent }),
            Done: ({ hex }) => Checking.Read({ name, size, hex }),
            Failed: () => Checking.Failed({ name, size }),
          }),
        });
      },
    });
  },
  view: (h, { checking, over }) => {
    const again = h.button
      .class("button")
      .attr("type", "button")
      .on("click", CheckPageMessage.ClickedAgain())
      .children("Try another file");

    const near = ({ app, input, sha256 }: Known, { hex, name, size }: ReadOf) => {
      const page = app.get?.[input.id]?.page ?? null;
      const expected = input.size === null ? null : fileSize(input.size);

      return h.article
        .key("near")
        .class("result")
        .attr("data-match", "near")
        .children(
          Poster(h, app),
          h.div.class("stack").children(
            h.h2(`This looks like ${app.title}’s file, but it is not the same file.`),
            h.p(
              "It has the name ",
              mono(h, name),
              ", and other contents",
              // Two sizes that read the same would explain nothing.
              expected !== null && expected !== fileSize(size)
                ? `: ${fileSize(size)}, where the file PISCO knows is ${expected}`
                : "",
              ". It may be another version, or a download that did not finish.",
            ),
            h.p.class("hash").children(`fingerprint ${hex}`, h.br, `expected ${sha256.join(", or ")}`),
            h.div.class("row").children(
              page !== null &&
                h.a
                  .class("button", "button--primary")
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
        .class("result")
        .attr("data-match", "no")
        .children(
          h.div
            .class("stack")
            .children(
              h.h2("PISCO does not know this file yet."),
              h.p(
                mono(h, file.name),
                `, ${fileSize(file.size)}, is not the file of any app in the catalogue. If you think PISCO should run it, you can ask: it opens a public page on GitHub with the file’s name, size and fingerprint, and you say what it is. The file itself stays with you.`,
              ),
              h.p.class("hash").children(`fingerprint ${file.hex}`),
              h.div
                .class("row")
                .children(
                  h.a.class("button", "button--primary").attr("href", askFor(file)).children("Ask for it"),
                  again,
                ),
            ),
        );

    const trouble = (title: string, what: string) =>
      h.article
        .key("trouble")
        .class("result")
        .attr("data-match", "no")
        .children(h.div.class("stack").children(h.h2(title), h.p(what), h.div.class("row").children(again)));

    const answer = (file: ReadOf) =>
      AsyncResult.match(lastRead(h.queries.apps), {
        onInitial: () => h.p.class("empty").children("Reading the catalogue…"),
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
          .class("known")
          .attr("role", "list")
          .children(
            knownFiles(value).map(({ app, input }) =>
              h.li
                .key(`${app.name}/${input.id}`)
                .children(
                  h.a.attr("href", StoreRoute.App.href({ params: { name: app.name } })).children(fullTitle(app, ", ")),
                  mono(h, `${input.file}${input.size === null ? "" : ` · ${fileSize(input.size)}`}`),
                ),
            ),
          ),
    });

    return h.div.class("check").children(
      h.div.class("check__main").children(
        h.header
          .class("stack")
          .children(
            h.h1.class("t-title").children("Do you have the file?"),
            h.p
              .class("t-lede")
              .children(
                "Drop an installer, a zip or a cartridge dump. PISCO tells you whether it knows it, and what happens next. The file is read here, in this tab. It is never sent anywhere.",
              ),
          ),
        h.div
          .class("file-drop")
          .attr("data-drag-over", over ? "" : undefined)
          .onMount(FollowDrag().pipe(Mount.map((drag) => CheckPageMessage.Dragged({ drag }))))
          .children(
            DropIcon(h),
            h.span.class("file-drop__title").children("Drop the file anywhere on this page"),
            h.button
              .ref(ChooseButton)
              .class("button", "button--primary")
              .attrs({ type: "button", "aria-describedby": "drop-note" })
              .on("click", CheckPageMessage.ClickedChoose())
              .children("Choose a file"),
            h.span
              .class("t-small", "muted")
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
                .class("result")
                .attr("data-match", "reading")
                .children(
                  progress
                    .root(h.div.class("progress"))
                    .children(
                      h.div
                        .class("progress__head")
                        .children(
                          progress.label(h.span).children("Reading ", mono(h, checking.name)),
                          progress.value(h.span.class("num")),
                        ),
                      progress
                        .track(h.div.class("progress__track"))
                        .children(progress.indicator(h.div.class("progress__indicator"))),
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
              TooMany: () => trouble("One file at a time.", "Drop only the installer, the zip or the cartridge dump."),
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
        .class("stack")
        .attr("aria-labelledby", "known-files")
        .children(
          h.h2.attr("id", "known-files").class("t-label").children("Files PISCO knows"),
          known,
          h.p
            .class("t-small", "muted")
            .children(
              "PISCO knows the file an app is built from by its fingerprint. A file with another fingerprint is another file, even with the same name.",
            ),
        ),
    );
  },
});

export const CheckPage = CheckPageNoDeps.pipe(Component.provide(ReadApps.layer));
