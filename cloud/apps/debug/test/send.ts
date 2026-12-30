// SPDX-License-Identifier: GPL-2.0-or-later
// A request as curl would send it (node:http: fetch hides a length that is not said, and adds headers of its own).
import { request as httpRequest } from "node:http";
import { Effect } from "effect";

export interface Sent {
  readonly key: string | null;
  readonly method?: string;
  readonly body?: Uint8Array;
  /** the body's length is not said */
  readonly unsaid?: boolean;
}

export interface Answer {
  readonly status: number;
  readonly headers: Readonly<Record<string, string | ReadonlyArray<string> | undefined>>;
  readonly body: string;
}

export const send = (url: string, { key, method = "PUT", body, unsaid = false }: Sent) =>
  Effect.callback<Answer, Error>((resume) => {
    const headers = {
      ...(key === null ? null : { Authorization: `Bearer ${key}` }),
      ...(body === undefined || unsaid ? null : { "Content-Length": String(body.byteLength) }),
    };

    const request = httpRequest(url, { method, headers }, (response) => {
      const chunks: Array<Buffer> = [];
      response.on("data", (chunk: Buffer) => chunks.push(chunk));
      response.on("end", () =>
        resume(
          Effect.succeed({
            status: response.statusCode ?? 0,
            headers: response.headers,
            body: Buffer.concat(chunks).toString(),
          }),
        ),
      );
      response.on("error", (error) => resume(Effect.fail(error)));
    });

    request.on("error", (error) => resume(Effect.fail(error)));

    if (body !== undefined) {
      request.write(body);
    }

    request.end();
  });
