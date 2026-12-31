// SPDX-License-Identifier: GPL-2.0-or-later
// Takes the files of debug runs into a private bucket (cloud/README.md, "Debug runs"). It adds, and does nothing else: no
// address reads, lists, changes or deletes. What a file holds is not looked at.
import { D1, R2, Worker, Workers } from "@alchemy.run/cloudflare";
import { D1Layer } from "@alchemy.run/cloudflare/D1/SQL";
import type { HttpEffect } from "alchemy/Http";
import type { RuntimeContext } from "alchemy/RuntimeContext";
import { Effect, Layer, Redacted, Schema } from "effect";
import { Digest } from "effect/crypto";
import { HttpServerRequest, Url } from "effect/http";
import { compatibilityDate } from "../../site/src/compatibility.ts";
import { deployment } from "../../infra/deployment.ts";
import { Address, BucketKey } from "./names.ts";
import {
  answer,
  NoLength,
  NoSuchAddress,
  NotKept,
  NotPut,
  refusals,
  TooLarge,
  TooMany,
  UnknownKey,
} from "./refusals.ts";
import { DebugRuns, DebugTesters } from "./resources.ts";
import { TesterKey, Testers } from "./testers.ts";

const debugDomain = "pisco-debug.rccpr.tech";

/** The most bytes one file may have. */
const most = { samples: 256 * 1024, files: 8 * 1024 * 1024 } as const;

const addressed = Schema.decodeUnknownOption(Address);

/** A request's address as it wrote it. `//` is the address of nothing, not of another computer. */
const written = (url: string) =>
  Effect.fromResult(Url.fromString(url.startsWith("/") ? `http://debug${url}` : url)).pipe(
    Effect.mapError(() => new NoSuchAddress()),
  );

const bucketKey = Schema.encodeSync(BucketKey);
const bearer = Schema.decodeUnknownOption(Schema.TemplateLiteralParser(["Bearer ", TesterKey]));

const contentLength = Schema.decodeUnknownOption(
  Schema.NumberFromString.pipe(Schema.check(Schema.isInt(), Schema.isGreaterThanOrEqualTo(0))),
);

export class Debug extends Worker<Debug, { readonly fetch: HttpEffect<RuntimeContext> }>()("Debug") {}

const props = Effect.map(deployment, ({ prefix, production }) => ({
  name: `${prefix}-debug`,
  main: import.meta.url,
  compatibility: { date: compatibilityDate },
  observability: { enabled: true },
  ...(production ? { domain: debugDomain, workersDev: false } : { workersDev: true }),
}));

const database = Layer.unwrap(
  Effect.gen(function* () {
    const testers = yield* D1.QueryDatabase(yield* DebugTesters);

    return D1Layer(testers);
  }),
);

export default Debug.make(
  props,
  Effect.gen(function* () {
    const runs = yield* R2.ReadWriteBucket(yield* DebugRuns);
    const testers = yield* Testers;

    const limits = {
      samples: yield* Workers.RateLimit("SAMPLES", { namespaceId: 7201, simple: { limit: 120, period: 60 } }),
      files: yield* Workers.RateLimit("FILES", { namespaceId: 7202, simple: { limit: 10, period: 60 } }),
    };

    const authorize = Effect.fn("authorize")(function* (authorization: string | undefined) {
      const [, key] = yield* Effect.fromOption(bearer(authorization), () => new UnknownKey());

      const tester = yield* testers
        .withKey(Redacted.make(key))
        .pipe(Effect.mapError((cause) => new NotKept({ cause })));

      return yield* Effect.fromOption(tester, () => new UnknownKey());
    });

    const admit = Effect.fn("admit")(function* (kind: keyof typeof limits, label: string) {
      const { success } = yield* limits[kind]
        .limit({ key: label })
        .pipe(Effect.mapError((cause) => new NotKept({ cause })));

      return success ? undefined : yield* new TooMany();
    });

    /** Whether the file is new. One that is there stays as it is: asked for again, its first answer was lost. */
    const keep = Effect.fn("keep")(
      function* (key: string, body: HttpServerRequest.HttpServerRequest["stream"], length: number) {
        if ((yield* runs.head(key)) !== null) {
          return false;
        }

        // (a stream of nothing has no length R2 would take)
        const kept = yield* runs.put(key, length === 0 ? new Uint8Array() : body, {
          contentLength: length,
          onlyIf: { etagDoesNotMatch: "*" },
        });

        return kept !== null;
      },
      Effect.mapError((cause) => new NotKept({ cause })),
    );

    // The cheapest check first; the body is read only once everything else is right.
    const upload = Effect.gen(function* () {
      const request = yield* HttpServerRequest.HttpServerRequest;
      const { pathname } = yield* written(request.url);
      const place = yield* Effect.fromOption(addressed(pathname), () => new NoSuchAddress());

      if (request.method !== "PUT") {
        return yield* new NotPut();
      }

      const { label } = yield* authorize(request.headers["authorization"]);
      yield* admit(place.kind, label);
      const length = yield* Effect.fromOption(contentLength(request.headers["content-length"]), () => new NoLength());

      if (length > most[place.kind]) {
        return yield* new TooLarge({ most: most[place.kind] });
      }

      return (yield* keep(bucketKey({ ...place, label }), request.stream, length))
        ? answer(201, "Kept")
        : answer(200, "Already here");
    });

    return { fetch: upload.pipe(Effect.catchTags(refusals)) };
  }).pipe(
    Effect.provide(Testers.layer.pipe(Layer.provide([database, Digest.layerWebCrypto]))),
    Effect.provide([R2.ReadWriteBucketBinding, D1.QueryDatabaseBinding, Workers.RateLimitBinding]),
  ),
);
