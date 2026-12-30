// SPDX-License-Identifier: GPL-2.0-or-later
// Takes the files of debug runs into a private bucket (cloud/README.md, "Debug runs"). It adds, and does nothing else: no
// address reads, lists, changes or deletes. What a file holds is not looked at.
import { plain } from "../../site/src/respond.ts";
import { labelOf } from "./keys.ts";
import type { Key } from "./keys.ts";
import { keyOf, placeOf } from "./names.ts";

export interface Env {
  readonly RUNS: R2Bucket;
  readonly KEYS: ReadonlyArray<Key>;
  readonly SAMPLES: RateLimit;
  readonly FILES: RateLimit;
}

/** The most bytes one file may have. */
export const most = { samples: 256 * 1024, files: 8 * 1024 * 1024 } as const;

const lengthOf = (request: Request) => {
  const said = request.headers.get("Content-Length");

  return said !== null && /^\d{1,15}$/.test(said) ? Number(said) : null;
};

const here = () => plain(200, "Already here");

export default {
  // The cheapest check first; the body is read only once everything else is right.
  async fetch(request: Request, env: Env): Promise<Response> {
    const place = placeOf(new URL(request.url).pathname);

    if (place === null) {
      return plain(404, "Not found");
    }

    if (request.method !== "PUT") {
      return plain(405, "Method not allowed", { Allow: "PUT" });
    }

    const label = await labelOf(request.headers.get("Authorization"), env.KEYS);

    if (label === null) {
      return plain(401, "This key is not known", { "WWW-Authenticate": "Bearer" });
    }

    const limit = place.kind === "samples" ? env.SAMPLES : env.FILES;
    const { success } = await limit.limit({ key: label });

    if (!success) {
      return plain(429, "Too many at once: later", { "Retry-After": "60" });
    }

    const length = lengthOf(request);

    if (length === null) {
      return plain(411, "Content-Length is needed");
    }

    if (length > most[place.kind]) {
      return plain(413, `At most ${most[place.kind]} bytes`);
    }

    const key = keyOf(label, place);

    try {
      // A file that is there stays as it is. Asked for again, its first answer was lost: that is no error.
      if ((await env.RUNS.head(key)) !== null) {
        return here();
      }

      const kept = await env.RUNS.put(key, request.body, { onlyIf: { etagDoesNotMatch: "*" } });

      return kept === null ? here() : plain(201, "Kept");
    } catch (error) {
      console.error("not kept", key, error);

      return plain(503, "Not kept: later", { "Retry-After": "10" });
    }
  },
} satisfies ExportedHandler<Env>;
