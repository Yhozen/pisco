// SPDX-License-Identifier: GPL-2.0-or-later
// A page is made with an answer of the catalogue, and asks again in the browser. What it shows when that goes wrong.
import { assert, describe, it } from "@effect/vitest";
import { Cause, Option } from "effect";
import { AsyncResult } from "effect/reactivity";
import type { CatalogueApp } from "../src/catalogue/app.ts";
import { CatalogueUnreadable, lastRead, NoSuchApp } from "../src/catalogue/Catalogue.ts";
import { maze } from "./fixture.ts";

const made = AsyncResult.success<CatalogueApp, CatalogueUnreadable | NoSuchApp>(maze);

const then = (error: CatalogueUnreadable | NoSuchApp, previousSuccess = Option.some(made)) =>
  lastRead(AsyncResult.failure(Cause.fail(error), { previousSuccess }));

const unreadable = new CatalogueUnreadable({ message: "offline" });

describe("the catalogue read again", () => {
  it("keeps what the page was made with when it cannot be read", () => {
    assert.strictEqual(then(unreadable), made);
  });

  it("says so when there was nothing before", () => {
    assert.isTrue(AsyncResult.isFailure(then(unreadable, Option.none())));
  });

  it("an app that is no longer in it is gone", () => {
    assert.isTrue(AsyncResult.isFailure(then(new NoSuchApp({ name: "maze" }))));
  });
});
