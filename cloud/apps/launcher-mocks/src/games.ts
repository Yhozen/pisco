// SPDX-License-Identifier: GPL-2.0-or-later
// The games the mocks show: the catalogue's games (recipes/*/listing.toml), with the store's kinds and levels and the
// times measured (docs/research/launcher.md). `state` is where the game is on the computer the mocks pretend to be;
// `played` is a note the launcher would keep itself. `art` draws the title card: colours and a motif of ours, never a
// game's own art. Only Doom shows its frames, which PISCO draws (Freedoom, BSD-3-Clause).

export type State = "installed" | "free" | "steam" | "yours";

export type Level = "plays" | "starts" | "builds";

export type Motif = "frame" | "portals" | "paint" | "rocks" | "chambers" | "moon" | "stripes" | "maze" | "pyramid";

export interface Game {
  readonly name: string;
  readonly title: string;
  readonly sub?: string;
  readonly year: number;
  readonly system: string;
  readonly sysColor: string;
  readonly maker: string;
  readonly state: State;
  readonly played?: string;
  readonly size: string;
  // seconds a build took, measured, the compiler excluded
  readonly build?: number;
  readonly download?: { readonly size: string; readonly from: string };
  readonly level: Level;
  readonly devices: ReadonlyArray<"keyboard" | "mouse" | "gamepad">;
  readonly blurb: string;
  readonly note?: string;
  readonly art: {
    readonly a: string;
    readonly b: string;
    readonly ink: string;
    readonly motif: Motif;
    readonly face: "sans" | "serif" | "mono" | "wide";
  };
}

export const STATES: Record<
  State,
  { readonly label: string; readonly short: string; readonly dot: string; readonly act: string; readonly what: string }
> = {
  installed: { label: "Installed", short: "Installed", dot: "bg-installed", act: "Play", what: "On this computer." },
  free: {
    label: "Free from its maker",
    short: "Free",
    dot: "bg-free",
    act: "Get and play",
    what: "PISCO downloads it from its maker, checks it and builds it here. Minutes, once.",
  },
  steam: {
    label: "In your Steam library",
    short: "Steam",
    dot: "bg-steam",
    act: "Build and play",
    what: "Found in your Steam folder. PISCO builds it from your copy, here.",
  },
  yours: {
    label: "Needs your file",
    short: "Your file",
    dot: "bg-yours",
    act: "Choose your file",
    what: "Give PISCO the installer or the folder you have. It is checked here and never leaves this computer.",
  },
};

export const LEVELS: Record<Level, { readonly label: string; readonly what: string; readonly n: number }> = {
  plays: { label: "Plays", n: 3, what: "Played through; a recorded session matches the real system." },
  starts: { label: "Starts", n: 2, what: "Starts and shows what the real system shows. Not played through yet." },
  builds: { label: "Builds", n: 1, what: "Builds the same way every time. Not seen running yet." },
};

const win32 = { system: "Windows, 32-bit", sysColor: "bg-free" } as const;
const win64 = { system: "Windows, 64-bit", sysColor: "bg-muted" } as const;

const DOOM: Game = {
  name: "doom",
  title: "Doom",
  sub: "with Freedoom",
  year: 1993,
  system: "Xbox Series",
  sysColor: "bg-installed",
  maker: "id Software (the engine); the Freedoom project",
  state: "installed",
  played: "Played yesterday",
  size: "31.3 MB",
  level: "plays",
  devices: ["keyboard", "mouse", "gamepad"],
  blurb: "The 1993 shooter’s engine, built as an Xbox Series app, playing Freedoom’s free levels.",
  note: "First picture 2.4 s after Play.",
  art: { a: "#3a1410", b: "#0d0605", ink: "#ffffff", motif: "frame", face: "wide" },
};

export const GAMES: ReadonlyArray<Game> = [
  {
    name: "narbacular-drop",
    title: "Narbacular Drop",
    year: 2005,
    ...win32,
    maker: "Nuclear Monkey Software, students at DigiPen",
    state: "installed",
    played: "Played today",
    size: "51.6 MB",
    level: "plays",
    devices: ["keyboard", "mouse"],
    blurb: "Open two linked portals on the walls and walk through. A student game of 2005.",
    note: "Built on this Mac: 274 s from the click to playing, the compiler included.",
    art: { a: "#123744", b: "#06121a", ink: "#ffffff", motif: "portals", face: "sans" },
  },
  DOOM,
  {
    name: "tag",
    title: "Tag",
    sub: "The Power of Paint",
    year: 2008,
    ...win32,
    maker: "Tag Team, students at DigiPen",
    state: "free",
    size: "113.8 MB",
    build: 705,
    download: { size: "57 MB", from: "digipen.edu" },
    level: "plays",
    devices: ["keyboard", "mouse"],
    blurb: "Spray paint that makes you fast, bouncy or sticky, and cross a city with it.",
    art: { a: "#f1ebdf", b: "#d9cfbd", ink: "#1b1812", motif: "paint", face: "sans" },
  },
  {
    name: "ez-asteroids",
    title: "Asteroids",
    sub: "ezEngine 26.9",
    year: 2026,
    ...win64,
    maker: "the ezEngine developers",
    state: "free",
    size: "96 MB",
    build: 520,
    download: { size: "412 MB", from: "github.com" },
    level: "starts",
    devices: ["keyboard", "gamepad"],
    blurb: "ezEngine’s sample game: four ships among rocks.",
    art: { a: "#0d0f1a", b: "#03040a", ink: "#ffffff", motif: "rocks", face: "wide" },
  },
  {
    name: "ez-testing-chambers",
    title: "Testing Chambers",
    sub: "ezEngine 26.9",
    year: 2026,
    ...win64,
    maker: "the ezEngine developers",
    state: "free",
    size: "188 MB",
    build: 940,
    download: { size: "412 MB", from: "github.com" },
    level: "starts",
    devices: ["keyboard", "mouse"],
    blurb: "ezEngine’s first-person test level, in its standalone player.",
    art: { a: "#d7dbe0", b: "#9aa3ae", ink: "#11151a", motif: "chambers", face: "sans" },
  },
  {
    name: "daggerfall",
    title: "Daggerfall",
    sub: "The Elder Scrolls II",
    year: 1996,
    system: "DOS",
    sysColor: "bg-starts",
    maker: "Bethesda Softworks",
    state: "steam",
    size: "180 MB",
    build: 380,
    level: "starts",
    devices: ["keyboard", "mouse"],
    blurb: "A 1996 role-playing game, free on Steam. Its DOS program runs here, without DOSBox.",
    art: { a: "#3b1116", b: "#12060a", ink: "#f1d9a0", motif: "moon", face: "serif" },
  },
  {
    name: "mohaa",
    title: "Medal of Honor",
    sub: "Allied Assault, the demo",
    year: 2002,
    ...win32,
    maker: "2015, Inc.",
    state: "yours",
    size: "140 MB",
    build: 610,
    level: "plays",
    devices: ["keyboard", "mouse"],
    blurb: "The demo of a 2002 war shooter: its menus, a briefing and one level.",
    art: { a: "#3c4128", b: "#16180e", ink: "#e6dfc4", motif: "stripes", face: "wide" },
  },
  {
    name: "desire",
    title: "DESI:Re",
    year: 2026,
    ...win64,
    maker: "satokunDayo",
    state: "yours",
    size: "22 MB",
    build: 140,
    level: "plays",
    devices: ["keyboard"],
    blurb: "A short maze escape, on an engine its author wrote for Direct3D 12.",
    art: { a: "#3a1146", b: "#12051a", ink: "#ffd6f4", motif: "maze", face: "mono" },
  },
  {
    name: "montezumas-revenge-2600",
    title: "Montezuma’s Revenge",
    sub: "Atari 2600",
    year: 1984,
    system: "Atari 2600",
    sysColor: "bg-power-2",
    maker: "Parker Brothers",
    state: "yours",
    size: "0.4 MB",
    build: 35,
    level: "plays",
    devices: ["keyboard"],
    blurb: "Rooms of ladders, ropes and hazards, on a 1984 cartridge.",
    art: { a: "#5a3410", b: "#1f1006", ink: "#ffd98a", motif: "pyramid", face: "sans" },
  },
  {
    name: "montezumas-revenge-800xl",
    title: "Montezuma’s Revenge",
    sub: "Atari 800XL",
    year: 1984,
    system: "Atari 800XL",
    sysColor: "bg-yours",
    maker: "Parker Brothers",
    state: "yours",
    size: "0.6 MB",
    build: 40,
    level: "starts",
    devices: ["keyboard"],
    blurb: "The same pyramid, on the Atari home computer.",
    art: { a: "#123b3a", b: "#061514", ink: "#a8f0dc", motif: "pyramid", face: "sans" },
  },
];

// A name from the mocks' own addresses; an unknown one is a mistake in a link, and shows Doom.
export const byName = (name: string): Game => GAMES.find((g) => g.name === name) ?? DOOM;

// The game at a place in a list, or Doom past its end
export const gameAt = (list: ReadonlyArray<Game>, index: number): Game => list[index] ?? DOOM;
export const installed = GAMES.filter((g) => g.state === "installed");
export const toGet = GAMES.filter((g) => g.state !== "installed");

export const about = (seconds: number) => (seconds < 90 ? `${seconds} s` : `about ${Math.round(seconds / 60)} min`);

// A build's steps as the launcher shows them (cloud/packages/local BuildSteps). The shares are of the time measured
// for Narbacular Drop on the Mac, the compiler left out: it comes once.
export interface Step {
  readonly id: string;
  readonly label: string;
  readonly share: number;
  readonly parts?: number;
}

export const stepsOf = (g: Game): ReadonlyArray<Step> => [
  ...(g.download ? [{ id: "fetch", label: `Downloading from ${g.download.from}`, share: 0.16 }] : []),
  ...(g.state === "yours" ? [{ id: "read", label: "Reading your file", share: 0.06 }] : []),
  ...(g.state === "steam" ? [{ id: "read", label: "Reading it from your Steam folder", share: 0.06 }] : []),
  { id: "check", label: "Checking it is the right one", share: 0.04 },
  { id: "unpack", label: "Unpacking", share: 0.06 },
  { id: "compile", label: "Building it for this computer", share: 0.62, parts: 16 },
  { id: "pack", label: "Putting it in your library", share: 0.06 },
];

// Where a build is at, from 0 to 1 overall: the step, and how far into it.
export const stepAt = (g: Game, progress: number) => {
  const steps = stepsOf(g);
  const total = steps.reduce((n, s) => n + s.share, 0);
  let left = progress * total;
  let index = 0;

  while (index < steps.length - 1 && left >= (steps[index]?.share ?? 0)) {
    left -= steps[index]?.share ?? 0;
    index += 1;
  }

  const step = steps[index] ?? { id: "pack", label: "Putting it in your library", share: 1 };

  return { steps, index, step, within: Math.min(1, left / step.share) };
};
