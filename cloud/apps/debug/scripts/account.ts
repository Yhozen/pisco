// SPDX-License-Identifier: GPL-2.0-or-later
import { Config, Context, Effect, Layer, Redacted } from "effect";
import { FetchHttpClient, HttpClient, HttpClientRequest } from "effect/http";

/** Cloudflare's API for the account, with the developer's own login. */
export class Account extends Context.Service<Account, { readonly client: HttpClient.HttpClient }>()(
  "pisco-cloud/debug/Account",
) {
  static readonly layer = Layer.effect(
    Account,
    Effect.gen(function* () {
      const id = yield* Config.String("CLOUDFLARE_ACCOUNT_ID");
      const token = yield* Config.Redacted("CLOUDFLARE_API_TOKEN");

      const client = (yield* HttpClient.HttpClient).pipe(
        HttpClient.mapRequest((request) =>
          request.pipe(
            HttpClientRequest.prependUrl(`https://api.cloudflare.com/client/v4/accounts/${id}`),
            HttpClientRequest.bearerToken(Redacted.value(token)),
          ),
        ),
        HttpClient.filterStatusOk,
      );

      return Account.of({ client });
    }),
  ).pipe(Layer.provide(FetchHttpClient.layer));
}
