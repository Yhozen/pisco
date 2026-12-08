// SPDX-License-Identifier: GPL-2.0-or-later
// Finding an app: what the address's search asks for, and what of the catalogue answers it.
import { Array as Arr, Order, pipe } from "effect";
import type { CatalogueApp } from "./app.ts";
import type { Kind } from "./words.ts";
import { kindOf, LEVELS, systemOf } from "./words.ts";

export type KindFilter = "all" | Kind;

export type TypeFilter = "all" | "game" | "program";

export interface Filters {
  readonly q: string;
  readonly kind: KindFilter;
  readonly type: TypeFilter;
  readonly systems: ReadonlyArray<string>;
}

export interface Found {
  readonly groups: ReadonlyArray<{ readonly kind: Kind; readonly apps: ReadonlyArray<CatalogueApp> }>;
  readonly tests: ReadonlyArray<CatalogueApp>;
}

const groupOrder: ReadonlyArray<Kind> = ["here", "free", "yours", "later"];

const rankOf = ({ checked }: CatalogueApp): number =>
  checked === null || checked.level === null ? 0 : LEVELS[checked.level].rank;

// The best checked first, then games before programs; equals stay in the catalogue's order.
const byLevelThenType = Order.combine(
  Order.mapInput(Order.flip(Order.Number), rankOf),
  Order.mapInput(Order.Number, (app: CatalogueApp) => (app.type === "game" ? 0 : 1)),
);

const textOf = (app: CatalogueApp): string =>
  [app.title, app.subtitle, app.maker, app.year, systemOf(app).label, app.blurb].join(" ").toLowerCase();

// The test programs are there to check PISCO: the pages keep them apart, and no count has them.
export const isTest = (app: CatalogueApp): boolean => app.type === "test";

export const find = (apps: ReadonlyArray<CatalogueApp>, filters: Filters): Found => {
  const words = filters.q.toLowerCase().split(/\s+/).filter(Boolean);

  const fits = (app: CatalogueApp) =>
    (filters.kind === "all" || kindOf(app) === filters.kind) &&
    (filters.systems.length === 0 || filters.systems.includes(systemOf(app).id));

  const shown = pipe(
    apps,
    Arr.filter(
      (app) =>
        !isTest(app) &&
        fits(app) &&
        (filters.type === "all" || app.type === filters.type) &&
        words.every((word) => textOf(app).includes(word)),
    ),
    Arr.sort(byLevelThenType),
  );

  return {
    groups: groupOrder.flatMap((kind) => {
      const group = shown.filter((app) => kindOf(app) === kind);

      return group.length > 0 ? [{ kind, apps: group }] : [];
    }),
    tests: words.length > 0 ? [] : apps.filter((app) => isTest(app) && fits(app)),
  };
};
