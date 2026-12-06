// SPDX-License-Identifier: GPL-2.0-or-later
// What Vite gives for an imported image: its URL.
declare module "*.png" {
  const url: string;
  export default url;
}

// PISCO's own SHA-256 (web/sha256.mjs), which the player's worker uses too.
declare module "*/web/sha256.mjs" {
  export class Sha256 {
    update(bytes: Uint8Array): this;
    hex(): string;
  }
}

// The release of pisco, as JSON, put here by vite.config.ts.
interface ImportMeta {
  readonly env: { readonly VITE_PISCO_RELEASE?: string };
}
