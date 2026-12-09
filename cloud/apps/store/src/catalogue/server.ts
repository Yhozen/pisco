// SPDX-License-Identifier: GPL-2.0-or-later
// The catalogue the pages are made from, read in Node at build time. PISCO_CATALOGUE is a URL or a file, as it is
// for pisco; without it, the site's (PISCO_SITE, or production).
import { Config, Effect, Layer, Schema } from "effect";
import { readFile } from "node:fs/promises";
import { Catalogue, CatalogueUnreadable, readBuilder, readIndex } from "./Catalogue.ts";

const Where = Config.String("PISCO_CATALOGUE").pipe(
  Config.orElse(() =>
    Config.String("PISCO_SITE").pipe(
      Config.withDefault("https://pisco.rccpr.tech"),
      Config.map((site) => new URL("/catalogue/index.json", site).href),
    ),
  ),
);

const read = async (where: string): Promise<string> => {
  if (!/^https?:/.test(where)) {
    return readFile(where, "utf8");
  }

  const response = await fetch(where);

  if (!response.ok) {
    throw new Error(`${response.status} ${response.statusText}`);
  }

  return response.text();
};

export const layerNode = Layer.effect(
  Catalogue,
  Effect.gen(function* () {
    const where = yield* Where;

    const index = yield* Effect.tryPromise({
      try: () => read(where),
      catch: (cause) => new CatalogueUnreadable({ message: `${where}: ${String(cause)}` }),
    }).pipe(
      Effect.flatMap((text) =>
        Schema.decodeEffect(Schema.fromJsonString(Schema.Json))(text).pipe(
          Effect.mapError(() => new CatalogueUnreadable({ message: `${where} is not JSON` })),
        ),
      ),
      Effect.cached,
    );

    return Catalogue.of({ apps: Effect.flatMap(index, readIndex), builder: Effect.flatMap(index, readBuilder) });
  }),
);
