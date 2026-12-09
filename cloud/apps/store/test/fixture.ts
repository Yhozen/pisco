// SPDX-License-Identifier: GPL-2.0-or-later
// A small catalogue for the tests, in index.json's own form: an app of each kind, and a test program.
import { Effect, Layer } from "effect";
import type { CatalogueApp } from "../src/catalogue/app.ts";
import { TabBuild } from "@pisco-cloud/local/TabBuild";
import { Catalogue } from "../src/catalogue/Catalogue.ts";

const blank: CatalogueApp = {
  name: "blank",
  version: null,
  base: "base/linux-x64:1",
  platform: "linux-x64",
  needs: "pull",
  image: null,
  inputs: [],
  install: "pisco install blank",
  type: "program",
  title: "Blank",
  subtitle: null,
  year: null,
  maker: "Nobody",
  publisher: null,
  blurb: "Nothing.",
  about: ["Nothing at all."],
  controls: [],
  saves: null,
  get: null,
  build: null,
  needs_gpu: false,
  checked: null,
  measured: null,
  download: null,
  media: null,
  play: null,
};

const checked = (level: "plays" | "starts" | "builds") => ({
  level,
  note: "into level 2",
  oracle: "Wine",
  date: "2026-11-27",
});

export const cow: CatalogueApp = {
  ...blank,
  name: "cow",
  title: "Cow",
  install: "pisco install cow",
  checked: checked("starts"),
  play: "/play/1.0.0/?app=cow",
};

export const maze: CatalogueApp = {
  ...blank,
  name: "maze",
  title: "Maze",
  type: "game",
  platform: "xbox-series",
  year: 1993,
  install: "pisco install maze",
  needs_gpu: true,
  checked: checked("starts"),
  download: { bytes: 31_337_000, gzip: 11_000_000, files: 12 },
  media: { poster: "/media/maze/1.0.0/poster.png", recording: "/media/maze/1.0.0/recording.mp4" },
  play: "/play/1.0.0/?app=maze&needs=webgpu",
};

export const paint: CatalogueApp = {
  ...blank,
  name: "paint",
  title: "Paint",
  needs: "publisher",
  type: "game",
  platform: "windows-x86",
  maker: "Students",
  publisher: "The School",
  install: "pisco install paint",
  inputs: [
    { id: "installer", kind: "file", file: "Paint.exe", how: "publisher", sha256: ["ab".repeat(32)], size: 58_215_165 },
  ],
  get: { installer: { how: "Free from The School", page: "https://school.example/paint" } },
  build: { seconds: 705, machine: "4 cores", date: "2026-12-04" },
  in_tab: true,
  checked: checked("plays"),
};

export const pyramid: CatalogueApp = {
  ...blank,
  name: "pyramid",
  title: "Pyramid",
  needs: "yours",
  type: "game",
  platform: "atari-2600",
  year: 1984,
  install: "pisco install pyramid --input rom=<pyramid.bin>",
  inputs: [{ id: "rom", kind: "file", file: "pyramid.bin", how: "yours", sha256: null, size: null }],
  get: { rom: { how: "your dump of the cartridge", page: null } },
  checked: checked("plays"),
};

export const kernel: CatalogueApp = { ...blank, name: "kernel", title: "Kernel", needs: "checkout", install: null };

export const hello: CatalogueApp = { ...blank, name: "hello", title: "Hello", type: "test" };

export const apps: ReadonlyArray<CatalogueApp> = [cow, hello, kernel, maze, paint, pyramid];

// The builder in the page, as BP3 will publish it: its version and the bytes a first build fetches.
export const builder = { pisco: "0.3.0", bytes: 27_900_000 };

// With a browser that builds nothing: a page that does not build has nothing of it.
export const CatalogueFixture = Layer.mergeAll(
  Layer.succeed(Catalogue, Catalogue.of({ apps: Effect.succeed(apps), builder: Effect.succeed(builder) })),
  TabBuild.layerAbsent,
);
