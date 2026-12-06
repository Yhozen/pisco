// SPDX-License-Identifier: GPL-2.0-or-later
// The catalogue's facts in a person's words, as the mocks have them (docs/design/store/data.js).
import type { CatalogueApp, Level, Needs } from "./app.ts";

// What an app needs from a person. The catalogue's `needs` is the same thing in pisco's words.
export type Kind = "here" | "free" | "yours" | "later";

const kinds: Record<Needs, Kind> = { pull: "here", publisher: "free", yours: "yours", checkout: "later" };

export const kindOf = (app: CatalogueApp): Kind => kinds[app.needs];

export const KINDS: Record<Kind, { readonly label: string; readonly long: string; readonly what: string }> = {
  here: {
    label: "Runs here",
    long: "Runs in this tab",
    what: "We build it from its own source code and publish it. Nothing to install.",
  },
  free: {
    label: "Free download",
    long: "Free from its publisher",
    what: "PISCO downloads it from the publisher’s own site, checks it, and builds it on your computer. Minutes, once.",
  },
  yours: {
    label: "Your copy",
    long: "Bring your own copy",
    what: "You give PISCO the installer or the folder you have. It checks the file on your computer, then builds.",
  },
  later: {
    label: "Not yet",
    long: "Not ready for everyone yet",
    what: "It runs, but only from the source code for now.",
  },
};

export const LEVELS: Record<Level, { readonly label: string; readonly rank: number; readonly what: string }> = {
  plays: {
    label: "Plays",
    rank: 3,
    what: "Played through, and a recorded session matches the real system, picture by picture.",
  },
  starts: {
    label: "Starts",
    rank: 2,
    what: "Starts and shows what the real system shows. Not played through yet.",
  },
  builds: { label: "Builds", rank: 1, what: "Builds the same way every time. Not seen running yet." },
};

export interface System {
  // The mocks' name for it: the CSS colours a machine by it (data-system), and the address's ?system= has it.
  readonly id: string;
  readonly label: string;
  readonly long: string;
}

// The machines, by the catalogue's `platform`, in the order the filter shows them.
const systems: ReadonlyMap<string, System> = new Map([
  ["xbox-series", { id: "xbox", label: "Xbox Series", long: "an Xbox Series console" }],
  ["windows-x86", { id: "win32", label: "Windows, 32-bit", long: "a Windows PC of the 2000s" }],
  ["windows-x64", { id: "win64", label: "Windows, 64-bit", long: "a 64-bit Windows PC" }],
  ["linux-x64", { id: "linux", label: "Linux", long: "a Linux computer" }],
  ["microvm-x64", { id: "machine", label: "Linux machine", long: "a small x86-64 computer, Linux itself" }],
  ["dos", { id: "dos", label: "DOS", long: "a DOS PC of the 1990s" }],
  ["atari-2600", { id: "a2600", label: "Atari 2600", long: "an Atari 2600" }],
  ["atari-800xl", { id: "a800", label: "Atari 800XL", long: "an Atari 800XL" }],
  ["ps5", { id: "ps5", label: "PS5", long: "a PlayStation 5" }],
  ["android-x64", { id: "android", label: "Android", long: "an Android device" }],
]);

// A machine the catalogue has and this list does not yet is shown by the catalogue's name.
export const systemOf = ({ platform }: CatalogueApp): System =>
  systems.get(platform) ?? { id: platform, label: platform, long: platform };

// The machines some app of the catalogue is made for, in the list's order, the unknown ones last.
export const systemsOf = (apps: ReadonlyArray<CatalogueApp>): ReadonlyArray<System> => {
  const used = new Map(apps.map((app) => [systemOf(app).id, systemOf(app)]));
  const known = [...systems.values()].filter(({ id }) => used.has(id));
  const unknown = [...used.values()].filter(({ id }) => !known.some((system) => system.id === id));

  return [...known, ...unknown];
};

export const mb = (bytes: number): string => `${(bytes / 1e6).toFixed(bytes < 1e7 ? 1 : 0)} MB`;

// A person's file can be a cartridge of 8 KB or a disc of gigabytes.
export const fileSize = (bytes: number): string => {
  if (bytes < 1e6) {
    return `${Math.ceil(bytes / 1000)} KB`;
  }

  return bytes < 1e9 ? mb(bytes) : `${(bytes / 1e9).toFixed(1)} GB`;
};

// How long something took: "1.6 s", "4 min 12 s".
export const took = (ms: number): string => {
  const seconds = Math.round(ms / 1000);

  return ms < 59_950 ? `${(ms / 1000).toFixed(1)} s` : `${Math.floor(seconds / 60)} min ${seconds % 60} s`;
};

const minutes = (seconds: number): number => Math.max(1, Math.round(seconds / 60));

export const shortMinutes = (seconds: number): string => `~${minutes(seconds)} min`;

export const aboutMinutes = (seconds: number): string =>
  minutes(seconds) === 1 ? "about a minute" : `about ${minutes(seconds)} minutes`;

// The catalogue's notes start in lower case and end without a full stop: they are the part in brackets of a level.
export const sentence = (note: string): string =>
  `${note.charAt(0).toUpperCase()}${note.slice(1)}${/[.!?]$/.test(note) ? "" : "."}`;

export const verbOf = (app: CatalogueApp): string => (app.type === "game" ? "Play" : "Run");
