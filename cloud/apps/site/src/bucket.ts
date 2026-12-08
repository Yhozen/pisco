// SPDX-License-Identifier: GPL-2.0-or-later
import { isString } from "effect/Predicate";
import { acceptsGzip, rangeVerdict } from "./negotiate.ts";
import type { RangeVerdict } from "./negotiate.ts";
import { compressedKey } from "./paths.ts";
import { isolation, plain } from "./respond.ts";

const describe = (headers: Headers, object: R2Object) => {
  object.writeHttpMetadata(headers);
  headers.set("ETag", object.httpEtag);
};

const clientAcceptEncoding = (request: Request) => {
  const fromClient: unknown = request.cf?.clientAcceptEncoding;

  return isString(fromClient) ? fromClient : request.headers.get("Accept-Encoding");
};

const isHead = (request: Request) => request.method === "HEAD";

const hasBody = (object: R2Object): object is R2ObjectBody => "body" in object;

const withoutBody = (request: Request, headers: Headers, object: R2Object) => {
  if (isHead(request)) {
    headers.set("Content-Length", String(object.size));

    return new Response(null, { headers });
  }

  return new Response(null, { status: 304, headers });
};

const serveCompressed = async (request: Request, bucket: R2Bucket, key: string, headers: Headers) => {
  const object = isHead(request)
    ? await bucket.head(compressedKey(key))
    : await bucket.get(compressedKey(key), { onlyIf: request.headers });

  if (object === null) {
    return null;
  }

  describe(headers, object);
  headers.set("Content-Encoding", "gzip");

  if (!hasBody(object)) {
    return withoutBody(request, headers, object);
  }

  headers.set("Content-Length", String(object.size));

  return new Response(object.body, { headers, encodeBody: "manual" });
};

const serveRaw = async (request: Request, bucket: R2Bucket, key: string, headers: Headers) => {
  headers.set("Accept-Ranges", "bytes");
  const rangeHeader = isHead(request) ? null : request.headers.get("Range");
  let range: RangeVerdict = { kind: "ignore" };

  if (rangeHeader !== null) {
    const found = await bucket.head(key);

    if (found === null) {
      return plain(404, "Not found");
    }

    range = rangeVerdict(rangeHeader, found.size);

    if (range.kind === "refuse") {
      headers.set("Content-Range", `bytes */${found.size}`);

      return new Response(null, { status: 416, headers });
    }
  }

  const object = isHead(request)
    ? await bucket.head(key)
    : await bucket.get(
        key,
        range.kind === "serve"
          ? { range: { offset: range.offset, length: range.length }, onlyIf: request.headers }
          : { onlyIf: request.headers },
      );

  if (object === null) {
    return plain(404, "Not found");
  }

  describe(headers, object);

  if (!hasBody(object)) {
    return withoutBody(request, headers, object);
  }

  if (range.kind === "serve") {
    headers.set("Content-Range", `bytes ${range.offset}-${range.offset + range.length - 1}/${object.size}`);
    headers.set("Content-Length", String(range.length));

    return new Response(object.body, { status: 206, headers });
  }

  headers.set("Content-Length", String(object.size));

  return new Response(object.body, { headers });
};

export const serveObject = async (
  request: Request,
  bucket: R2Bucket,
  key: string,
  cacheControl: string,
): Promise<Response> => {
  const headers = new Headers(isolation);
  headers.set("Cache-Control", cacheControl);
  headers.set("Vary", "Accept-Encoding");

  const compressed =
    request.headers.get("Range") === null && acceptsGzip(clientAcceptEncoding(request))
      ? await serveCompressed(request, bucket, key, headers)
      : null;

  return compressed ?? serveRaw(request, bucket, key, headers);
};
