// SPDX-License-Identifier: GPL-2.0-or-later
// A small shelf for the tests, in the catalogue's own form: a game of each way of getting it, and a program.
import type { SteamApp } from "@pisco-cloud/local/Local";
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

// A game Steam ships in two parts, each an input of its own: its data, and its program for one system.
export const temple: CatalogueApp = {
  ...pyramid,
  name: "temple",
  title: "Temple",
  install: "pisco install temple",
  inputs: [
    {
      id: "data",
      kind: "folder",
      file: "Temple",
      how: "yours",
      sha256: ["cd".repeat(32)],
      size: null,
      steam: { app: 7, path: "" },
    },
    {
      id: "engine",
      kind: "folder",
      file: "bin",
      how: "yours",
      sha256: ["ef".repeat(32)],
      size: null,
      steam: { app: 7, path: "bin" },
    },
  ],
  get: {
    data: { how: "your own copy, installed by Steam", page: "https://shop.example/temple" },
    engine: { how: "its Windows program, the folder bin", page: "https://shop.example/temple" },
  },
};

// The same, with a file its program needs that its own maker gives to anybody.
export const abbey: CatalogueApp = {
  ...temple,
  name: "abbey",
  title: "Abbey",
  inputs: [
    ...temple.inputs,
    {
      id: "runtime",
      kind: "file",
      file: "runtime.exe",
      how: "publisher",
      sha256: ["12".repeat(32)],
      size: 6_510_136,
      url: ["https://runtime.example/runtime.exe"],
    },
  ],
};

// The same, with a file of the person's that Steam does not ship: Strife's and Super Hexagon's kind.
export const chapel: CatalogueApp = {
  ...temple,
  name: "chapel",
  title: "Chapel",
  install: "pisco install chapel",
  inputs: [
    ...temple.inputs,
    { id: "redist", kind: "folder", file: "redist", how: "yours", sha256: ["34".repeat(32)], size: null },
  ],
};

// A row of GET /v1/steam: Steam has the input here, or not. `without`: it has the game here, but not this part of it.
export const inSteam = (app: string, input: string, has: "found" | "none" | "without"): SteamApp => ({
  app,
  input,
  found: has === "found" ? { path: `/steam/${app}` } : null,
  install: "steam://install/7",
  depot_line: `download_depot 7 ${input === "data" ? 71 : 72} 5`,
  other: has === "without" ? { path: `/steam/${app}` } : null,
});

const castleInSteam = inSteam("castle", "rom", "found");

export const kernel: CatalogueApp = { ...blank, name: "kernel", title: "Kernel", needs: "checkout", install: null };

export const installedMaze: Game = {
  app: maze,
  installed: { play: "/play/0.3.0/?app=maze", window: false },
  steam: [],
};

// Installed, with another way to start it.
export const twoWays: Game = {
  app: { ...maze, name: "camp", title: "Camp" },
  installed: {
    play: "/play/0.3.0/?app=camp",
    window: false,
    starts: [{ id: "dx12", title: "Direct3D 12" }],
  },
  steam: [],
};

// Installed, and played by PISCO's native host in a window of its own.
export const windowed: Game = {
  app: { ...maze, name: "rays", title: "Rays" },
  installed: { play: "/play/0.3.0/?app=rays", window: true },
  steam: [],
};

export const shelf: ReadonlyArray<Game> = [
  installedMaze,
  { app: { ...maze, name: "maze2", title: "Maze 2" }, installed: null, steam: [] },
  { app: paint, installed: null, steam: [] },
  { app: pyramid, installed: null, steam: [] },
  { app: castle, installed: null, steam: [castleInSteam] },
  { app: kernel, installed: null, steam: [] },
];
