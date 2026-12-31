// SPDX-License-Identifier: GPL-2.0-or-later
// Why an upload is not taken, and what the sender is told (cloud/README.md, "Debug runs").
import { Effect, Schema } from "effect";
import { HttpServerResponse } from "effect/http";
import { isolation } from "../../site/src/respond.ts";

export class NoSuchAddress extends Schema.TaggedError<NoSuchAddress>()("NoSuchAddress", {}) {}

export class NotPut extends Schema.TaggedError<NotPut>()("NotPut", {}) {}

export class UnknownKey extends Schema.TaggedError<UnknownKey>()("UnknownKey", {}) {}

export class TooMany extends Schema.TaggedError<TooMany>()("TooMany", {}) {}

export class NoLength extends Schema.TaggedError<NoLength>()("NoLength", {}) {}

export class TooLarge extends Schema.TaggedError<TooLarge>()("TooLarge", { most: Schema.Int }) {}

export class NotKept extends Schema.TaggedError<NotKept>()("NotKept", { cause: Schema.Defect() }) {}

export const answer = (status: number, text: string, headers: Record<string, string> = {}) =>
  HttpServerResponse.text(text, {
    status,
    contentType: "text/plain; charset=utf-8",
    headers: { ...isolation, "Cache-Control": "no-store", ...headers },
  });

/** The answer to each, for Effect.catchTags. */
export const refusals = {
  NoSuchAddress: () => Effect.succeed(answer(404, "Not found")),
  NotPut: () => Effect.succeed(answer(405, "Method not allowed", { Allow: "PUT" })),
  UnknownKey: () => Effect.succeed(answer(401, "This key is not known", { "WWW-Authenticate": "Bearer" })),
  TooMany: () => Effect.succeed(answer(429, "Too many at once: later", { "Retry-After": "60" })),
  NoLength: () => Effect.succeed(answer(411, "Content-Length is needed")),
  TooLarge: ({ most }: TooLarge) => Effect.succeed(answer(413, `At most ${most} bytes`)),
  NotKept: ({ cause }: NotKept) =>
    Effect.logError("not kept", cause).pipe(Effect.as(answer(503, "Not kept: later", { "Retry-After": "10" }))),
};
