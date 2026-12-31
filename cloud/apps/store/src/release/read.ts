// SPDX-License-Identifier: GPL-2.0-or-later
// Finds the newest release of pisco, in Node, when the pages are made. It reads the repository's tags and the release's
// own files: GitHub's API answers an address only 60 times an hour.
import type { Release } from "./release.ts";
import { newerFirst } from "./release.ts";

const repository = "https://github.com/Yhozen/pisco";

type Ask = (url: string, init?: RequestInit) => Promise<Response>;

// v0.2.0, and not v0.2.0-bun.1, which is an experiment.
export const versionsIn = (refs: string): ReadonlyArray<string> =>
  [...new Set([...refs.matchAll(/refs\/tags\/v(\d+\.\d+\.\d+)$/gm)].flatMap(([, version]) => version ?? []))].toSorted(
    newerFirst,
  );

const sizeOf = async (ask: Ask, url: string): Promise<number | null> => {
  const response = await ask(url, { method: "HEAD" });

  return response.ok ? Number(response.headers.get("content-length")) : null;
};

export const readRelease = async (ask: Ask = fetch): Promise<Release> => {
  const refs = await ask(`${repository}.git/info/refs?service=git-upload-pack`);

  if (!refs.ok) {
    throw new Error(`${repository}: ${refs.status} ${refs.statusText}`);
  }

  for (const version of versionsIn(await refs.text())) {
    const files = `${repository}/releases/download/v${version}`;

    const larger = async (system: string) => {
      const sizes = await Promise.all(
        ["arm64", "x86_64"].map((cpu) => sizeOf(ask, `${files}/pisco-${system}-${cpu}.tar.gz`)),
      );

      return sizes.includes(null) ? null : Math.max(...sizes.map(Number));
    };

    const [installer, mac, linux, installerWindows, archiveWindows] = await Promise.all([
      sizeOf(ask, `${files}/install.sh`),
      larger("macos"),
      larger("linux"),
      sizeOf(ask, `${files}/install.ps1`),
      sizeOf(ask, `${files}/pisco-windows-x86_64.tar.gz`),
    ]);

    // A tag whose release is still a draft has no files anyone can fetch: the one before it is the newest.
    if (installer !== null && mac !== null && linux !== null) {
      // Both or neither: the line for Windows needs its installer and its archive.
      const windows = installerWindows === null ? null : archiveWindows;

      return { version, bytes: { mac, linux, windows } };
    }
  }

  throw new Error(`${repository} has no release of pisco`);
};
