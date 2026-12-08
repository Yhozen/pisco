// SPDX-License-Identifier: GPL-2.0-or-later
export const acceptsGzip = (acceptEncoding: string | null): boolean =>
  (acceptEncoding ?? "").split(",").some((entry) => {
    const [coding = "", ...parameters] = entry.split(";").map((part) => part.trim().toLowerCase());
    const quality = parameters.find((parameter) => parameter.startsWith("q="));

    return (coding === "gzip" || coding === "*") && (quality === undefined || Number(quality.slice(2)) > 0);
  });

export type RangeVerdict =
  | { readonly kind: "serve"; readonly offset: number; readonly length: number }
  | { readonly kind: "refuse" }
  | { readonly kind: "ignore" };

const ignore: RangeVerdict = { kind: "ignore" };
const refuse: RangeVerdict = { kind: "refuse" };

export const rangeVerdict = (header: string, size: number): RangeVerdict => {
  const match = /^bytes=(\d*)-(\d*)$/.exec(header.trim());

  if (match === null) {
    return ignore;
  }

  const [, first = "", last = ""] = match;

  if (first === "" && last === "") {
    return ignore;
  }

  if (first === "") {
    const suffix = Math.min(Number(last), size);

    return suffix > 0 ? { kind: "serve", offset: size - suffix, length: suffix } : refuse;
  }

  const offset = Number(first);

  if (last !== "" && Number(last) < offset) {
    return ignore;
  }

  if (offset >= size) {
    return refuse;
  }

  const end = last === "" ? size - 1 : Math.min(Number(last), size - 1);

  return { kind: "serve", offset, length: end - offset + 1 };
};
