// SPDX-License-Identifier: GPL-2.0-or-later
// "Do you have the file?" as a person meets it, with the drops and the worker's words given by the test.
import { assert, describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { HtmlCommand, HtmlFiles } from "effect/ui/html";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { Locator } from "effect/ui/testing";
import type { CatalogueApp } from "../src/catalogue/app.ts";
import { Drag, FollowDrag, ReadFile } from "../src/file/browser.ts";
import { Reading } from "../src/file/fingerprint.ts";
import { CheckPageNoDeps } from "../src/pages/Check.ts";
import { apps, pyramid } from "./fixture.ts";

const right = "ab".repeat(32);
const wrong = "cd".repeat(32);

const answer = Locator.inside(HtmlLocator.role("article"), HtmlLocator.role("heading", { level: 2 }));
const link = (name: string) => HtmlLocator.role("link", { name });
const button = (name: string) => HtmlLocator.role("button", { name });
const zone = HtmlLocator.role("group", { name: "Check a file" });

const fileOf = (name: string, text = "a game") => new File([text], name);
const dropped = (...files: ReadonlyArray<File>) => Drag.Dropped({ files });

const open = (catalogue: ReadonlyArray<CatalogueApp> = apps) =>
  Effect.map(HtmlScene.make(CheckPageNoDeps, {}), (s) => s.loaded("apps", catalogue).expectMount(FollowDrag()));

const check = (file: File, hex: string, catalogue?: ReadonlyArray<CatalogueApp>) =>
  Effect.map(open(catalogue), (s) =>
    s.mounted(FollowDrag, dropped(file)).next(ReadFile, Reading.Done({ hex })).end(ReadFile),
  );

describe("CheckPage", () => {
  it.effect("before a file there is no answer, and the files it knows are listed", () =>
    Effect.gen(function* () {
      const s = yield* open();
      s.expect(answer)
        .toBeAbsent()
        .expect(HtmlLocator.role("listitem"))
        .toHaveCount(1)
        .expect(link("Paint"))
        .toHaveAttribute("href", "/apps/paint");
    }),
  );

  it.effect("the mark answers a drag over the page, until it leaves", () =>
    Effect.gen(function* () {
      const s = yield* open();
      s.mounted(FollowDrag, Drag.Entered())
        .expect(zone)
        .toHaveAttribute("data-drag-over", "")
        .mounted(FollowDrag, Drag.Left())
        .expect(zone)
        .toHaveAttribute("data-drag-over", false)
        .mounted(FollowDrag, Drag.Entered())
        .mounted(FollowDrag, dropped(fileOf("a.exe")))
        .expect(zone)
        .toHaveAttribute("data-drag-over", false)
        .next(ReadFile, Reading.Failed())
        .end(ReadFile);
    }),
  );

  it.effect("the file an app expects is named, with what happens next", () =>
    Effect.gen(function* () {
      const s = yield* check(fileOf("whatever.exe"), right);
      s.expect(answer)
        .toHaveText("This is Paint.")
        .expect(Locator.text("It is the file The School gives away: Paint.exe, 1 KB, the same file to the last byte."))
        .toExist()
        .expect(Locator.text("PISCO builds Paint on your computer: about 12 minutes, once."))
        .toExist()
        .expect(link("Get PISCO to build it"))
        .toHaveAttribute("href", "/get?app=paint")
        .expect(link("See Paint’s page"))
        .toHaveAttribute("href", "/apps/paint");
    }),
  );

  it.effect("what else an app needs from a person is said", () =>
    Effect.gen(function* () {
      const rom = { kind: "file", how: "yours", size: null } as const;

      const two: CatalogueApp = {
        ...pyramid,
        inputs: [
          { ...rom, id: "rom", file: "pyramid.bin", sha256: [right] },
          { ...rom, id: "bios", file: "BIOS", sha256: null },
        ],
        get: { bios: { how: "from your console", page: null } },
      };

      const s = yield* check(fileOf("pyramid.bin"), right, [two]);
      s.expect(answer)
        .toHaveText("This is Pyramid, 1984.")
        .expect(Locator.text("It also needs BIOS. From your console."))
        .toExist();
    }),
  );

  it.effect("a file with its name and other contents is not it, and the right one is a link away", () =>
    Effect.gen(function* () {
      const s = yield* check(fileOf("Paint.exe"), wrong);
      s.expect(answer)
        .toHaveText("This looks like Paint’s file, but it is not the same file.")
        .expect(
          Locator.text(
            "It has the name Paint.exe, and other contents: 1 KB, where the file PISCO knows is 58 MB. It may be another version, or a download that did not finish.",
          ),
        )
        .toExist()
        .expect(link("Download it again from The School"))
        .toHaveAttribute("href", "https://school.example/paint")
        .expect(link("Get PISCO to build it"))
        .toBeAbsent();
    }),
  );

  it.effect("a file nobody knows can be asked for: its name, size and fingerprint, and nothing of it", () =>
    Effect.gen(function* () {
      const s = yield* check(fileOf("A & B.exe", "secret contents"), wrong);
      s.expect(answer)
        .toHaveText("PISCO does not know this file yet.")
        .expect(link("Ask for it"))
        .toHaveAttribute(
          "href",
          `https://github.com/Yhozen/pisco/issues/new?title=An+app%3A+A+%26+B.exe&body=File%3A+A+%26+B.exe%0ASize%3A+15+bytes%0Asha256%3A+${wrong}%0AWhat+it+is%3A+`,
        );
      s.click(button("Try another file")).resolve(HtmlCommand.Focus, { found: true }).expect(answer).toBeAbsent();
    }),
  );

  it.effect("another file takes the place of the one being read", () =>
    Effect.gen(function* () {
      const s = yield* open();
      const second = fileOf("Paint.exe");
      s.mounted(FollowDrag, dropped(fileOf("first.iso")))
        .next(ReadFile, Reading.Read({ percent: 40 }))
        .mounted(FollowDrag, dropped(second))
        .expectExact(ReadFile.make({ file: second }))
        .next(ReadFile, Reading.Done({ hex: wrong }))
        .end(ReadFile)
        .expect(answer)
        .toHaveText(/^This looks like Paint/);
    }),
  );

  it.effect("several files at once are refused, and stop the one being read", () =>
    Effect.gen(function* () {
      const s = yield* open();
      s.mounted(FollowDrag, dropped(fileOf("first.iso")))
        .mounted(FollowDrag, dropped(fileOf("a"), fileOf("b")))
        .expect(answer)
        .toHaveText("One file at a time.");
      assert.deepStrictEqual(
        s.interrupted.map(({ name }) => name),
        ["ReadFile"],
      );
    }),
  );

  it.effect("what cannot be read, a folder, says so", () =>
    Effect.gen(function* () {
      const s = yield* open();
      s.mounted(FollowDrag, dropped(fileOf("DAGGER")))
        .next(ReadFile, Reading.Failed())
        .end(ReadFile)
        .expect(answer)
        .toHaveText("This could not be read.");
    }),
  );

  it.effect("the button opens the picker; closing it without a file changes nothing", () =>
    Effect.gen(function* () {
      const s = yield* check(fileOf("Paint.exe"), right);
      s.click(button("Choose a file"))
        .resolve(HtmlFiles.Pick, { opened: true, files: [] })
        .expect(answer)
        .toHaveText("This is Paint.")
        .click(button("Choose a file"))
        .resolve(HtmlFiles.Pick, { opened: true, files: [fileOf("other")] })
        .next(ReadFile, Reading.Done({ hex: wrong }))
        .end(ReadFile)
        .expect(answer)
        .toHaveText("PISCO does not know this file yet.");
    }),
  );
});
