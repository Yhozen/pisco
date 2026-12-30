// SPDX-License-Identifier: GPL-2.0-or-later
// Who may send debug runs. A key is 32 random bytes; only its sha256 is here, from which it cannot be found, so this list may
// be public. `pnpm debug:key` makes one. Taking a line out ends that key at the next deploy.
export type Key = {
  readonly label: string;
  readonly sha256: string;
};

export const keys: ReadonlyArray<Key> = [
  { label: "owner", sha256: "452cb1d166a6665b9b311f704aeecd1a8ab2b5e79c098df9fefcc03d8223eca0" },
];

export const keyPrefix = "pisco_";
const bearer = /^Bearer (pisco_[A-Za-z0-9_-]{43})$/;

const hex = (bytes: ArrayBuffer) =>
  Array.from(new Uint8Array(bytes), (byte) => byte.toString(16).padStart(2, "0")).join("");

/** Whose key an `Authorization` header holds; null when it holds none of these. */
export const labelOf = async (header: string | null, known: ReadonlyArray<Key>): Promise<string | null> => {
  const [, key] = bearer.exec(header ?? "") ?? [];

  if (key === undefined) {
    return null;
  }

  const sha256 = hex(await crypto.subtle.digest("SHA-256", new TextEncoder().encode(key)));

  return known.find((entry) => entry.sha256 === sha256)?.label ?? null;
};
