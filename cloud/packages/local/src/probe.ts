// SPDX-License-Identifier: GPL-2.0-or-later
// Asking whether PISCO runs on this computer (docs/spec/local.md, "Other origins"): the one question its server answers
// to this site.
import { Effect, Schema } from "effect";
import { Command, Mount } from "effect/ui";

export const LocalVersion = Schema.Struct({ pisco: Schema.String });

// A browser may ask the person before a site reaches their own computer (Chrome's "loopback-network" permission).
// "unknown" is a browser without that permission, which has nothing to ask.
export const MayReach = Schema.Literals(["granted", "prompt", "denied", "unknown"]);

export type MayReach = typeof MayReach.Type;

// Chrome's name for it, and the one before. TypeScript's DOM library has neither; a browser throws for one it does not
// know.
type Reaching = "loopback-network" | "local-network-access";

declare global {
  interface Permissions {
    query(permission: { readonly name: Reaching }): Promise<PermissionStatus>;
  }
}

const permission = async (name: Reaching): Promise<MayReach> => (await navigator.permissions.query({ name })).state;

export const mayReach: Effect.Effect<MayReach> = Effect.suspend(() =>
  Effect.tryPromise(() => permission("loopback-network")).pipe(
    Effect.catch(() => Effect.tryPromise(() => permission("local-network-access"))),
    Effect.orElseSucceed((): MayReach => "unknown"),
  ),
);

export const ReadMayReach = Mount.make("ReadMayReach", {}, (_: HTMLElement) => mayReach);

const decodeVersion = Schema.decodeUnknownEffect(LocalVersion);

// Null when nothing answers, or something else does. The wait is long: the browser may be asking the person.
export const askLocal: Effect.Effect<string | null> = Effect.tryPromise(async (signal) => {
  const response = await fetch("http://127.0.0.1:7472/v1/version", {
    cache: "no-store",
    credentials: "omit",
    signal,
  });

  const answer: unknown = await response.json();

  return answer;
}).pipe(
  Effect.flatMap(decodeVersion),
  Effect.map(({ pisco }): string | null => pisco),
  Effect.timeout("1 minute"),
  Effect.orElseSucceed(() => null),
);

export const AskLocal = Command.make("AskLocal", {}, () => askLocal);

// Whether PISCO serves this very page (the store on a person's computer, docs/spec/local.md): its version, or null on
// the web, where the same address is the site's and is not PISCO's API.
export const servedHere: Effect.Effect<string | null> = Effect.tryPromise(async (signal) => {
  const response = await fetch("/v1/version", { cache: "no-store", signal });

  // SAFETY: widening only; the answer is decoded by decodeVersion below.
  return response.ok ? ((await response.json()) as unknown) : null;
}).pipe(
  Effect.flatMap((answer) =>
    answer === null ? Effect.succeed(null) : decodeVersion(answer).pipe(Effect.map(({ pisco }) => pisco)),
  ),
  Effect.orElseSucceed((): string | null => null),
);

export const ReadServedHere = Mount.make("ReadServedHere", {}, (_: HTMLElement) => servedHere);

// Whether PISCO is on this computer, as far as a page can tell without the browser asking the person: it serves
// this page, or it answers at 127.0.0.1 where the browser has allowed this site to ask already. Asked on every
// dropped file, the other way would make Chrome ask each time.
export const piscoHereWith = (o: {
  readonly servedHere: Effect.Effect<string | null>;
  readonly mayReach: Effect.Effect<MayReach>;
  readonly askLocal: Effect.Effect<string | null>;
}): Effect.Effect<boolean> =>
  Effect.gen(function* () {
    if ((yield* o.servedHere) !== null) {
      return true;
    }

    return (yield* o.mayReach) === "granted" ? (yield* o.askLocal) !== null : false;
  });

export const piscoHere = piscoHereWith({ servedHere, mayReach, askLocal });
