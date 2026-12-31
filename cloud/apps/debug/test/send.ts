// SPDX-License-Identifier: GPL-2.0-or-later
// A request as curl would send it (node:http: fetch hides a length that is not said, and adds headers of its own).
import { request as httpRequest } from "node:http";
import { Effect } from "effect";

export interface Sent {
  readonly key: string | null;
  readonly method?: string;
  readonly body?: Uint8Array;
  /** what Content-Length says, when it is not the body's length; null: nothing */
  readonly says?: number | null;
}

export interface Answer {
  readonly status: number;
  readonly headers: Readonly<Record<string, string | ReadonlyArray<string> | undefined>>;
  readonly body: string;
}

export const send = (url: string, { key, method = "PUT", body, says = body?.byteLength ?? null }: Sent) =>
  Effect.callback<Answer, Error>((resume) => {
    const headers = {
      ...(key === null ? null : { Authorization: `Bearer ${key}` }),
      ...(says === null ? null : { "Content-Length": String(says) }),
    };

    const request = httpRequest(url, { method, headers }, (response) => {
      const chunks: Array<Buffer> = [];
      response.on("data", (chunk: Buffer) => chunks.push(chunk));
      response.on("end", () => {
        // (one that is refused may be answered before all that was said is sent)
        request.destroy();
        resume(
          Effect.succeed({
            status: response.statusCode ?? 0,
            headers: response.headers,
            body: Buffer.concat(chunks).toString(),
          }),
        );
      });
      response.on("error", (error) => resume(Effect.fail(error)));
    });

    request.on("error", (error) => resume(Effect.fail(error)));

    if (body !== undefined) {
      request.write(body);
    }

    request.end();
  });
