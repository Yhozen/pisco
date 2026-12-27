// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// The programs in the dock: how each is started in the guest, the app ids its windows have, and its icon.
export interface App { id: string; name: string; cmd: string[]; ids: string[]; icon: string; words: string; /** Its window before it has said one. */ size: { w: number; h: number }; env?: string; /** Its title bar, if not the colour of its top edge. */ tint?: string; }
const box = (a: string, b: string, art: string) => `<svg viewBox="0 0 48 48"><defs><linearGradient id="ID" x1="0" y1="0" x2="0" y2="1"><stop stop-color="${a}"/><stop offset="1" stop-color="${b}"/></linearGradient></defs><rect x="2" y="2" width="44" height="44" rx="11" fill="url(#ID)"/>${art}<rect x="2.5" y="2.5" width="43" height="43" rx="10.5" fill="none" stroke="#fff" stroke-opacity=".16"/></svg>`;
const line = (d: string, c = "#fff", w = 3) => `<path d="${d}" fill="none" stroke="${c}" stroke-width="${w}" stroke-linecap="round" stroke-linejoin="round"/>`;
let n = 0;
const icon = (a: string, b: string, art: string) => box(a, b, art).replaceAll("ID", `g${n++}`);
export const APPS: App[] = [
	{ id: "terminal", tint: "#16181d", size: { w: 760, h: 460 }, name: "Terminal", cmd: ["foot", "-T", "Terminal"], ids: ["foot", "footclient"], words: "shell console foot sh", icon: icon("#3a404c", "#16181d", line("M13 17l7 7-7 7") + line("M25 32h10", "#9bd08a")) },
	{ id: "files", size: { w: 640, h: 480 }, name: "Files", // (one process has all its windows, found by a socket in the runtime folder: a folder of its own makes each start a process)
		env: "XDG_RUNTIME_DIR=$(mktemp -d) WAYLAND_DISPLAY=/run/user/1000/wayland-0", cmd: ["pcmanfm", "/home/player"], ids: ["pcmanfm"], words: "folder manager pcmanfm", icon: icon("#6fb3f7", "#2f74d0", `<path d="M10 16a3 3 0 013-3h7l4 4h11a3 3 0 013 3v13a3 3 0 01-3 3H13a3 3 0 01-3-3z" fill="#fff" fill-opacity=".55"/><path d="M10 22h28v11a3 3 0 01-3 3H13a3 3 0 01-3-3z" fill="#fff"/>`) },
	{ id: "editor", size: { w: 640, h: 480 }, name: "Editor", cmd: ["mousepad", "/home/player/Documents/Welcome.txt"], ids: ["mousepad", "org.xfce.mousepad"], words: "text notes mousepad write", icon: icon("#fbfaf7", "#dcd8ce", line("M13 15h22M13 22h22M13 29h13", "#8b8678", 2.4) + `<path d="M27 35l1.2-5L37 21.2a2.2 2.2 0 013.1 0l.7.7a2.2 2.2 0 010 3.1L32 33.8z" fill="#e8703a"/>`) },
	{ id: "calculator", size: { w: 366, h: 345 }, name: "Calculator", cmd: ["galculator"], ids: ["galculator"], words: "maths numbers galculator", icon: icon("#ffb454", "#ee7d22", line("M17 13v8M13 17h8M28 17h8M14 28l6 6M20 28l-6 6M28 29h8M28 34h8")) },
	{ id: "pictures", size: { w: 720, h: 480 }, name: "Pictures", env: "LD_PRELOAD=/usr/lib/libmimalloc-insecure.so.2:/usr/lib/libnox11.so", cmd: ["gpicview", "/home/player/Pictures/Ridges.png"], ids: ["gpicview"], words: "image viewer photo gpicview", icon: icon("#8fd6c4", "#2f9c86", `<circle cx="32" cy="17" r="4" fill="#fff6c8"/><path d="M8 36l10-13 8 9 4-4 10 8z" fill="#fff"/>`) },
	{ id: "tasks", tint: "#16181d", size: { w: 760, h: 460 }, name: "Tasks", cmd: ["foot", "-a", "tasks", "-T", "Tasks", "htop"], ids: ["tasks"], words: "processes monitor cpu memory htop", icon: icon("#b78cf2", "#6b45c0", line("M9 26h7l4-11 7 20 4-9h8")) },
];
export const DOOM: App = { id: "doom", tint: "#1b1715", size: { w: 640, h: 480 }, name: "Doom", cmd: ["doom"], ids: ["doom"], words: "game freedoom play", icon: icon("#d0452f", "#5f1410", `<path d="M24 10c7 0 11 5 11 11 0 4-2 6-3 8l-1 5H17l-1-5c-1-2-3-4-3-8 0-6 4-11 11-11z" fill="#f3e6d2"/><circle cx="19" cy="22" r="3.2" fill="#4a0f0c"/><circle cx="29" cy="22" r="3.2" fill="#4a0f0c"/>` + line("M21 34v-4M24 34v-4M27 34v-4", "#4a0f0c", 1.6)) };
/** The same file translated to wasm ahead of time by pisco's lifter. */
export const DOOM_WASM: App = { ...DOOM, cmd: ["doom", "--wasm"] };
export const OTHER = icon("#9aa3b2", "#5b6474", line("M14 17h20v15H14zM14 21h20", "#fff", 2.4));
export const ISAS = [
	{ id: "x86_64", name: "x86-64" },
	{ id: "aarch64", name: "AArch64" },
	{ id: "riscv64", name: "RISC-V" },
] as const;
