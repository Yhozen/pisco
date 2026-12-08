// SPDX-License-Identifier: GPL-2.0-or-later
import { request as httpRequest } from "node:http";
import { request as httpsRequest } from "node:https";
import { Effect } from "effect";

export interface RawResponse {
  readonly status: number;
  readonly headers: Readonly<Record<string, string | undefined>>;
  readonly body: Buffer;
}

export const rawGet = (url: string, headers: Record<string, string> = {}, method = "GET") =>
  Effect.callback<RawResponse, Error>((resume) => {
    const send = url.startsWith("https:") ? httpsRequest : httpRequest;

    const request = send(url, { method, headers }, (response) => {
      const chunks: Array<Buffer> = [];
      response.on("data", (chunk: Buffer) => chunks.push(chunk));
      response.on("end", () => {
        const flat: Record<string, string | undefined> = {};

        for (const [name, value] of Object.entries(response.headers)) {
          flat[name] = Array.isArray(value) ? value.join(", ") : value;
        }

        resume(Effect.succeed({ status: response.statusCode ?? 0, headers: flat, body: Buffer.concat(chunks) }));
      });
      response.on("error", (error) => resume(Effect.fail(error)));
    });

    request.on("error", (error) => resume(Effect.fail(error)));
    request.end();
  });
