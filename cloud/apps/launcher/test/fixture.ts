// SPDX-License-Identifier: GPL-2.0-or-later
// A small shelf for the tests, in the catalogue's own form: a game of each way of getting it, and a program.
import type { CatalogueApp } from "@pisco-cloud/store/catalogue/app";
import type { Game } from "../src/shelf/shelf.ts";

const blank: CatalogueApp = {
  name: "blank",
  version: null,
  base: "base/linux-x64:1",
  platform: "linux-x64",
  needs: "pull",
  image: null,
  inputs: [],
  install: "pisco install blank",
  type: "game",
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
  needs_gpu: true,
  checked: null,
  measured: null,
  download: null,
  media: null,
  play: null,
};

export const maze: CatalogueApp = {
  ...blank,
  name: "maze",
  title: "Maze",
  platform: "xbox-series",
  year: 1993,
  devices: ["keyboard", "gamepad"],
  controls: [{ keys: "Arrows", does: "Move" }],
  checked: { level: "plays", note: null, oracle: "its own source", date: null },
  download: { bytes: 31_337_000, gzip: 11_000_000, files: 12 },
};

export const paint: CatalogueApp = {
  ...blank,
  name: "paint",
  title: "Paint",
  needs: "publisher",
  platform: "windows-x86",
  maker: "Students",
  publisher: "The School",
  inputs: [
    {
      id: "installer",
      kind: "file",
      file: "Paint.exe",
      how: "publisher",
      sha256: ["ab".repeat(32)],
      size: 58_215_165,
      url: ["https://school.example/files/Paint.exe"],
    },
  ],
  build: { seconds: 431, machine: "4 cores", date: "2026-12-04" },
};

export const pyramid: CatalogueApp = {
  ...blank,
  name: "pyramid",
  title: "Pyramid",
  needs: "yours",
  platform: "atari-2600",
  install: "pisco install pyramid --input rom=<pyramid.bin>",
  inputs: [{ id: "rom", kind: "file", file: "pyramid.bin", how: "yours", sha256: null, size: null }],
  get: { rom: { how: "your dump of the cartridge", page: null } },
};

export const castle: CatalogueApp = { ...pyramid, name: "castle", title: "Castle", install: "pisco install castle" };

export const kernel: CatalogueApp = { ...blank, name: "kernel", title: "Kernel", needs: "checkout", install: null };

export const installedMaze: Game = {
  app: maze,
  installed: { play: "/play/0.3.0/?app=maze", window: false },
  inSteam: false,
};

// Installed, and played by PISCO's native host in a window of its own.
export const windowed: Game = {
  app: { ...maze, name: "rays", title: "Rays" },
  installed: { play: "/play/0.3.0/?app=rays", window: true },
  inSteam: false,
};

export const shelf: ReadonlyArray<Game> = [
  installedMaze,
  { app: { ...maze, name: "maze2", title: "Maze 2" }, installed: null, inSteam: false },
  { app: paint, installed: null, inSteam: false },
  { app: pyramid, installed: null, inSteam: false },
  { app: castle, installed: null, inSteam: true },
  { app: kernel, installed: null, inSteam: false },
];
