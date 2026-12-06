// SPDX-License-Identifier: GPL-2.0-or-later
// The fingerprint against another implementation's (Node's), and what a file's name and fingerprint are taken for.
import { assert, describe, it } from "@effect/vitest";
import { createHash } from "node:crypto";
import { Sha256 } from "../../../../web/sha256.mjs";
import type { CatalogueApp } from "../src/catalogue/app.ts";
import { Reading, read } from "../src/file/fingerprint.ts";
import { knownFiles, recognise } from "../src/file/recognise.ts";
import { apps, kernel, paint } from "./fixture.ts";

const bytesOf = (length: number) => Uint8Array.from({ length }, (_, at) => (at * 31 + (at >> 8)) & 255);

const nodes = (bytes: Uint8Array) => createHash("sha256").update(bytes).digest("hex");

const readAll = async (file: Blob) => {
  const said: Array<Reading> = [];
  await read(file, (reading) => said.push(reading));

  return said;
};

describe("the fingerprint", () => {
  it("is the same in pieces of any length, around the edges of a block", () => {
    for (const length of [0, 1, 55, 56, 63, 64, 65, 119, 120, 128, 1000]) {
      const bytes = bytesOf(length);

      for (const piece of [1, 7, 63, 64, 65, 1000]) {
        const hash = new Sha256();

        for (let at = 0; at < length; at += piece) {
          hash.update(bytes.subarray(at, at + piece));
        }

        assert.strictEqual(hash.hex(), nodes(bytes), `${length} bytes in pieces of ${piece}`);
      }
    }
  });

  it("is said last, after how far it is, a hundred times at most", async () => {
    const bytes = bytesOf(20_000_000);
    const said = await readAll(new File([bytes], "big.bin"));
    const percents = said.flatMap((reading) => ("percent" in reading ? [reading.percent] : []));
    assert.deepStrictEqual(said.at(-1), Reading.Done({ hex: nodes(bytes) }));
    assert.strictEqual(percents.at(-1), 100);
    assert.isAtMost(percents.length, 100);
    assert.deepStrictEqual(
      percents,
      percents.toSorted((a, b) => a - b),
    );
  });

  it("an empty file has one, and a file that cannot be read says so", async () => {
    assert.deepStrictEqual(await readAll(new File([], "empty")), [Reading.Done({ hex: nodes(bytesOf(0)) })]);

    const gone = new File(["x"], "gone");

    gone.stream = () =>
      new ReadableStream({
        start: (controller) => controller.error(new Error("NotFoundError")),
      });

    assert.deepStrictEqual(await readAll(gone), [Reading.Failed()]);
  });
});

describe("recognise", () => {
  const known = knownFiles(apps);
  const right = "ab".repeat(32);
  const wrong = "cd".repeat(32);

  it("knows the files a person can have, by their fingerprints alone", () => {
    const built: CatalogueApp = {
      ...kernel,
      needs: "pull",
      inputs: [{ id: "program", kind: "file", file: "../out/kernel", how: "built", sha256: [right], size: null }],
    };

    assert.deepStrictEqual(
      knownFiles([...apps, built]).map(({ input }) => input.file),
      ["Paint.exe"],
    );
  });

  it("the same contents are the file, whatever its name", () => {
    assert.deepStrictEqual(recognise(known, { name: "renamed.bin", hex: right }).match, "yes");
  });

  it("any of the fingerprints an app takes will do", () => {
    const two: CatalogueApp = { ...paint, inputs: paint.inputs.map((input) => ({ ...input, sha256: [wrong, right] })) };
    assert.deepStrictEqual(recognise(knownFiles([two]), { name: "x", hex: right }).match, "yes");
  });

  it("its name with other contents is a near miss, also as a browser numbers it or in other capitals", () => {
    for (const name of ["Paint.exe", "PAINT.EXE", "Paint (1).exe", "Paint(2).exe"]) {
      assert.strictEqual(recognise(known, { name, hex: wrong }).match, "near", name);
    }
  });

  it("another file is not known", () => {
    for (const name of ["SETUP.EXE", "Paint.exe.zip", "My Paint.exe", ""]) {
      assert.strictEqual(recognise(known, { name, hex: wrong }).match, "no", name);
    }
  });
});
