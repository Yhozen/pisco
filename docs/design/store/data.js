// SPDX-License-Identifier: GPL-2.0-or-later
// What the mocks show of each app. The fields the catalogue's index.json has today (pisco 0.2.0: name,
// display_name, version, platform, needs, level, inputs' sha256 / size / url / where, install) are copied from it;
// every other field is one the store needs and index.json did not have then (docs/folded.md#store-engineering-asks;
// the fields as built are in docs/spec/catalogue.md). Measured numbers say where and how they were measured.

export const SYSTEMS = {
  xbox: { label: 'Xbox Series', long: 'an Xbox Series console' },
  win32: { label: 'Windows, 32-bit', long: 'a Windows PC of the 2000s' },
  win64: { label: 'Windows, 64-bit', long: 'a 64-bit Windows PC' },
  linux: { label: 'Linux', long: 'a Linux computer' },
  machine: { label: 'Linux machine', long: 'a small x86-64 computer, Linux itself' },
  dos: { label: 'DOS', long: 'a DOS PC of the 1990s' },
  a2600: { label: 'Atari 2600', long: 'an Atari 2600' },
  a800: { label: 'Atari 800XL', long: 'an Atari 800XL' },
  ps5: { label: 'PS5', long: 'a PlayStation 5' },
};

// The three kinds, in a person's words. `needs` is index.json's word for the same thing.
export const KINDS = {
  here: { label: 'Runs here', long: 'Runs in this tab', needs: 'pull', what: 'We build it from its own source code and publish it. Nothing to install.' },
  free: { label: 'Free download', long: 'Free from its publisher', needs: 'publisher', what: 'PISCO downloads it from the publisher’s own site, checks it, and builds it on your computer. Minutes, once.' },
  yours: { label: 'Your copy', long: 'Bring your own copy', needs: 'yours', what: 'You give PISCO the installer or the folder you have. It checks the file on your computer, then builds.' },
  later: { label: 'Not yet', long: 'Not ready for everyone yet', needs: 'checkout', what: 'It runs, but only from the source code for now.' },
};

// How far an app is checked (docs/spec/sessions.md#levels), for a person
export const LEVELS = {
  plays: { label: 'Plays', rank: 3, what: 'Played through, and a recorded session matches the real system, picture by picture.' },
  starts: { label: 'Starts', rank: 2, what: 'Starts and shows what the real system shows. Not played through yet.' },
  builds: { label: 'Builds', rank: 1, what: 'Builds the same way every time. Not seen running yet.' },
};

// Doom's frames and the three Linux programs' output are ours to show (we build them from their sources).
// For everything else the store shows a title card, never the game's own art.
export const APPS = [
  {
    name: 'doom', title: 'Doom', subtitle: 'with Freedoom', kind: 'here', type: 'game', system: 'xbox', year: 1993,
    maker: 'id Software (the engine), the Freedoom project (the levels, art and sound)', version: 'doomgeneric, Freedoom 0.13.0',
    blurb: 'The 1993 shooter’s engine, built as an Xbox Series app, playing Freedoom’s free levels.',
    about: ['Doom’s engine as an Xbox Series console app, with Freedoom: free levels, art and sound its community made to replace the original’s.',
      'The console build runs here as it is. Its Direct3D 12 drawing goes to your graphics card through WebGPU, its sound to your speakers, and it reads the keyboard or a gamepad.'],
    level: 'plays', levelNote: 'Its timedemo, every frame, equals the same Doom built for this computer.',
    poster: { type: 'frame', src: 'media/doom-frame.png', alt: 'Doom with Freedoom: a corridor of brown stone, a shotgun in the foreground' },
    download: { bytes: 31_337_000, compressed: 11_000_000, parts: 'the game 1.8 MB, its levels and sounds 28.8 MB, the console program 0.6 MB' },
    measured: { firstFrame: 1.6, where: 'in Chrome 158 on Linux, 4 cores, WebGPU on SwiftShader (no graphics card), served from the same machine: 1.1 to 1.9 s over four runs' },
    needsGpu: true, recording: 'media/doom-loop.mp4',
    controls: [['Arrows', 'move'], ['Ctrl', 'fire'], ['Space', 'open doors'], ['Enter', 'choose'], ['Esc', 'the menu'], ['A gamepad', 'works too']],
    saves: 'Saved games stay in this browser, for this site.',
    licences: [['doomgeneric (the engine)', 'GPL-2.0'], ['Freedoom 0.13.0', 'BSD-3-Clause'], ['PISCO, the Xbox Series system', 'GPL-2.0-or-later']],
    sources: [['doomgeneric', 'https://github.com/ozkriff/doomgeneric'], ['Freedoom', 'https://freedoom.github.io/']],
    install: 'pisco install doom', imageSize: '31.3 MB',
  },
  {
    name: 'fastfetch', title: 'fastfetch', kind: 'here', type: 'program', system: 'linux', year: 2026, maker: 'fastfetch-cli', version: '2.71.0',
    blurb: 'Tells you what computer it is on. Here, it finds a Linux PC that is your browser.',
    about: ['A Linux command-line program that prints a picture and a list: the system, the processor, the memory.',
      'It was compiled for Linux on x86-64. Here it asks its questions of the Linux that PISCO imitates in this tab, and prints what it is told.'],
    level: 'starts', levelNote: 'What it prints equals the same program on Linux, for everything that is not about the machine.',
    poster: { type: 'text', src: 'fastfetch' },
    download: { bytes: 9_580_000, parts: 'the program 8.6 MB' },
    measured: { done: 1.8, where: 'in Chrome 158 on Linux, 4 cores, served from the same machine: 1.6 to 2.0 s over two runs' },
    needsGpu: false, licences: [['fastfetch', 'MIT'], ['musl (its C library)', 'MIT'], ['PISCO, the Linux system', 'GPL-2.0-or-later']],
    sources: [['fastfetch', 'https://github.com/fastfetch-cli/fastfetch']], install: 'pisco install fastfetch', imageSize: '8.6 MB',
  },
  {
    name: 'neofetch', title: 'neofetch', kind: 'here', type: 'program', system: 'linux', year: 2020, maker: 'Dylan Araps', version: '7.1.0',
    blurb: 'fastfetch’s elder: a bash script that starts dozens of small programs to find out.',
    about: ['A bash script. To learn about the machine it starts other programs (uname, cat, grep) and reads what they print.',
      'Here every one of those programs is a process of its own, started and waited for, as on Linux.'],
    level: 'starts', levelNote: 'What it prints equals the same script on Linux, run with bash and with busybox.',
    poster: { type: 'text', src: 'neofetch' },
    download: { bytes: 40_380_000, parts: 'bash, busybox and the script: 14.9 MB, some fetched once per process' },
    measured: { done: 8.2, where: 'in Chrome 158 on Linux, 4 cores, served from the same machine' },
    needsGpu: false, licences: [['neofetch', 'MIT'], ['bash', 'GPL-3.0-or-later'], ['busybox', 'GPL-2.0']],
    sources: [['neofetch', 'https://github.com/dylanaraps/neofetch']], install: 'pisco install neofetch', imageSize: '14.9 MB',
  },
  {
    name: 'cowsay', title: 'cowsay', kind: 'here', type: 'program', system: 'linux', year: 1999, maker: 'Tony Monroe, and cowsay-org', version: '3.8.4',
    blurb: 'A cow says what you type. A Perl program, with Perl itself running here.',
    about: ['A small Perl program that draws a cow saying your words. Perl 5.44, compiled for Linux, runs it in this tab.'],
    level: 'starts', levelNote: 'Its cow equals the cow on Linux.',
    poster: { type: 'text', src: 'cowsay' }, args: 'Hello from PISCO',
    download: { bytes: 56_090_000, parts: 'Perl and its library, 80.5 MB on disk' },
    measured: { done: 3.7, where: 'in Chrome 158 on Linux, 4 cores, served from the same machine' },
    needsGpu: false, licences: [['cowsay', 'GPL-3.0'], ['Perl 5.44', 'GPL-1.0-or-later OR Artistic-1.0']],
    sources: [['cowsay', 'https://github.com/cowsay-org/cowsay']], install: 'pisco install cowsay', imageSize: '87.0 MB',
  },
  {
    name: 'tag', title: 'Tag', subtitle: 'The Power of Paint', kind: 'free', type: 'game', system: 'win32', year: 2008,
    maker: 'Tag Team, students at DigiPen', publisher: 'DigiPen',
    blurb: 'Paint the city to run fast, jump high and stick to walls. A student game of 2008.',
    about: ['A first-person game from DigiPen’s students: you spray paint that makes you fast, bouncy or sticky, and cross a city with it.',
      'DigiPen gives it away on its site. PISCO downloads it from there, checks it is the same file, and builds it on your computer.'],
    build: { s: 705, size: '113.8 MB' }, level: 'plays', levelNote: 'Into its second level: played by hand on a real graphics card through level 3, and a recorded session matches Windows (Wine) picture by picture.',
    poster: { type: 'title' },
    input: { file: 'Tag_setup.exe', bytes: 58_215_165, sha256: 'bb69d916e788c6a658e4b75e945efd6960ce4ddef1f5cc0ce6db86efccbe8113', url: 'http://downloads.digipen.edu/arcade/downloads/043/Tag_setup.exe', page: 'https://www.digipen.edu/showcase/student-games/tag-the-power-of-paint' },
    needsGpu: true, controls: [['W A S D', 'move'], ['Mouse', 'look'], ['Left button', 'spray'], ['Wheel', 'change paint'], ['Space', 'jump']],
    saves: 'Its progress stays on your computer.',
    licences: [['Tag', 'DigiPen’s: free to download, not ours to share']], install: 'pisco install tag',
  },
  {
    name: 'narbacular-drop', title: 'Narbacular Drop', kind: 'free', type: 'game', system: 'win32', year: 2005,
    maker: 'Nuclear Monkey Software, students at DigiPen', publisher: 'DigiPen',
    blurb: 'Open two portals and walk through. The student game of 2005 that came before Portal.',
    about: ['A princess escapes a dungeon by opening two connected portals on its walls.',
      'DigiPen gives it away on its site. PISCO downloads it from there, checks it, and builds it on your computer.'],
    build: { s: 431, size: '51.6 MB' }, level: 'plays', levelNote: 'Its first level, played as a recorded session, matches Windows (Wine) at 7 checkpoints, picture and sound.',
    poster: { type: 'title' },
    input: { file: 'narbacular_drop_setup.exe', bytes: 26_853_453, sha256: '0966948f956c5e9362d465e749a70dbfd2be1baadd7104e67b257d73248d7121', url: 'http://downloads.digipen.edu/arcade/downloads/047/narbacular_drop_setup.exe', page: 'https://www.digipen.edu/showcase/student-games/narbacular-drop' },
    needsGpu: true, controls: [['W A S D', 'move'], ['Mouse', 'look'], ['Left, right button', 'the two portals'], ['Space', 'jump']],
    saves: 'Its settings stay on your computer.', licences: [['Narbacular Drop', 'DigiPen’s: free to download, not ours to share']], install: 'pisco install narbacular-drop',
  },
  {
    name: 'mohaa', title: 'Medal of Honor: Allied Assault', subtitle: 'single-player demo', kind: 'yours', type: 'game', system: 'win32', year: 2002,
    maker: '2015, Inc.; Electronic Arts',
    blurb: 'The demo’s one level of the 2002 war shooter, on a Quake III engine.',
    about: ['The single-player demo of the 2002 shooter: its menus, a briefing and one level.',
      'We do not have the right to give it to you. If you have the demo’s download, PISCO checks it on your computer and builds it there. The file never leaves your computer.'],
    level: 'plays', levelNote: 'Its menus and the level match Windows (Wine) within 0.4 of 255 per pixel; its sound within 0.3 dB. Played by hand on a real graphics card: still to do.',
    poster: { type: 'title' },
    input: { file: 'mohaaspdemo.zip', bytes: 183_768_515, sha256: '236e23d9bcf07ac9a6b5a862a4b6f25f5566ceeab4072278b54407e9ffc22197', where: 'The demo’s download, mohaaspdemo.zip, as game sites have kept it since 2002.' },
    needsGpu: true, controls: [['W A S D', 'move'], ['Mouse', 'look and fire'], ['R', 'reload'], ['Esc', 'the menu']],
    saves: 'Its settings stay on your computer.', licences: [['The demo', 'Electronic Arts’: yours to keep, not ours to share']], install: 'pisco install mohaa --input installer=~/Downloads/mohaaspdemo.zip',
  },
  {
    name: 'desire', title: 'DESI:Re', kind: 'yours', type: 'game', system: 'win64', year: 2026, maker: 'satokunDayo', version: '0.1',
    blurb: 'A short maze escape on its author’s own Direct3D 12 engine.',
    about: ['A one-stage maze escape, on an engine its author wrote in C++20 for Direct3D 12. Free on itch.io.',
      'Download it there, then give PISCO the zip and Microsoft’s C++ runtime from a Windows PC. Both are checked on your computer.'],
    level: 'plays', levelNote: 'Played in Chrome on an M1 MacBook Pro at about 38 frames a second; its pictures match Windows (Wine).',
    poster: { type: 'title' },
    input: { file: 'DESI-Re-v0.1-Windows-x64.zip', sha256: '98e6f722bdf5d6395e61742b45d2600cf2d2689ef79da3a1c79096cf8d7ff634', where: 'Free at satokundayo.itch.io/desire', page: 'https://satokundayo.itch.io/desire', also: 'Microsoft’s C++ runtime for x64, 14.38 or later' },
    needsGpu: true, licences: [['DESI:Re', 'its author’s']], install: 'pisco install desire --input download=… --input redist=…',
  },
  {
    name: 'montezumas-revenge-2600', title: 'Montezuma’s Revenge', subtitle: 'Atari 2600', kind: 'yours', type: 'game', system: 'a2600', year: 1984, maker: 'Parker Brothers',
    blurb: 'Rooms of ladders, ropes and skulls, on a 1984 cartridge.',
    about: ['Panama Joe crosses an Aztec pyramid room by room. The Atari 2600 cartridge of 1984.',
      'Give PISCO your copy of the cartridge. Its 6502 code is compiled ahead of time; there is no emulator.'],
    level: 'plays', levelNote: 'Two whole games, its memory and picture equal Stella’s at every frame. Its sound is still to check.',
    poster: { type: 'title' },
    input: { file: 'montezuma_revenge.bin', sha256: null, where: 'A dump of the cartridge (for example, the one in ale-py 0.12.1)' },
    needsGpu: true, controls: [['Arrows', 'the joystick'], ['Space', 'fire (jump)']], install: 'pisco install montezumas-revenge-2600 --input rom=…',
  },
  {
    name: 'montezumas-revenge-800xl', title: 'Montezuma’s Revenge', subtitle: 'Atari 800XL', kind: 'yours', type: 'game', system: 'a800', year: 1984, maker: 'Parker Brothers',
    blurb: 'The same pyramid, on the Atari home computer.',
    about: ['The 800XL’s version of the game, with more colour than the 2600’s.'],
    level: 'starts', levelNote: 'Starts, draws and plays. 19 of its 595 pictures equal atari800’s so far.',
    poster: { type: 'title' }, input: { file: 'Montezuma’s Revenge.rom', where: 'A dump of the cartridge' },
    needsGpu: true, install: 'pisco install montezumas-revenge-800xl --input rom=…',
  },
  {
    name: 'daggerfall', title: 'The Elder Scrolls II: Daggerfall', kind: 'yours', type: 'game', system: 'dos', year: 1996, maker: 'Bethesda Softworks', draft: true,
    blurb: 'The 1996 role-playing game, free on Steam. Its DOS program runs here, without DOSBox.',
    about: ['Bethesda gives Daggerfall away on Steam. Its DOS program is compiled ahead of time; DOSBox is only used to check it.'],
    level: 'starts', levelNote: 'Through character creation and into Privateer’s Hold, with its sound effects and music. Not in the catalogue yet.',
    poster: { type: 'title' }, input: { file: 'the DAGGER folder', where: 'Steam (app 1812390), free' }, needsGpu: true,
  },
  {
    name: 'ps5-raymarch', title: 'Raymarching tech demo', kind: 'free', type: 'program', system: 'ps5', year: 2025, maker: 'Alexius0815', version: '1.4', draft: true,
    blurb: 'PS5 homebrew: three scenes drawn by the processor, with music and the pad.',
    about: ['A demo written for the PS5 with its open homebrew tools: ten threads draw three scenes in AVX2 code.'],
    level: 'starts', levelNote: 'Its three scenes, the pad and the music. Not in the catalogue yet.',
    poster: { type: 'title' }, input: { file: 'the v1.4 release', where: 'its author’s GitHub releases' }, needsGpu: true,
  },
  {
    name: 'linux', title: 'Linux', subtitle: '6.18, with busybox', kind: 'later', type: 'program', system: 'machine', year: 2026, maker: 'Linus Torvalds and the kernel’s developers', version: '6.18.65',
    blurb: 'The kernel itself, compiled to run here, with a shell to type into.',
    about: ['Linux 6.18 and busybox, compiled ahead of time for a small imitated computer. It boots to a shell in about a second.'],
    level: 'starts', levelNote: 'Its first programs print what they print on QEMU.', poster: { type: 'title' }, needsGpu: false,
  },
  { name: 'hello32', title: 'hello, 32-bit', kind: 'here', type: 'test', system: 'win32', blurb: 'Seven checks of a 32-bit Windows program.', level: 'starts', imageSize: '2.6 MB', poster: { type: 'text', src: 'hello32' }, install: 'pisco install hello32', needsGpu: false },
  { name: 'hello64', title: 'hello, 64-bit', kind: 'here', type: 'test', system: 'win64', blurb: 'The same, as a 64-bit Windows program.', level: 'starts', imageSize: '1.0 MB', poster: { type: 'text', src: 'hello32' }, install: 'pisco install hello64', needsGpu: false },
  { name: 'linux-hello', title: 'hello, for Linux', kind: 'here', type: 'test', system: 'linux', blurb: 'A Linux program that says hello.', level: 'starts', imageSize: '0.8 MB', poster: { type: 'text', src: 'hello32' }, install: 'pisco install linux-hello', needsGpu: false },
];

// Real output, recorded from pisco 0.2.0's images (pisco run, SW_TTY=100x30), for posters and for when a program
// cannot run here. ANSI colours are kept as classes (store.js turns them into spans).
export const OUTPUT = {
  cowsay: ' __________________\n< Hello from PISCO >\n ------------------\n        \\   ^__^\n         \\  (oo)\\_______\n            (__)\\       )\\/\\\n                ||----w |\n                ||     ||',
  hello32: '[PASS] fib(20) recursion\n[PASS] match / arithmetic\n[PASS] indirect calls\n[PASS] sort on stack\n[PASS] f64 sum\n[PASS] fnv hash\n[PASS] VirtualAlloc memory',
};

export const byName = (n) => APPS.find((a) => a.name === n);
// a build's time, measured on 4 cores (pisco 0.2.0, 2026-12-04, the CPU shared with a browser)
export const buildTime = (a) => a.build ? `about ${Math.round(a.build.s / 60)} minutes` : 'a few minutes';
export const mb = (bytes) => `${(bytes / 1e6).toFixed(bytes < 1e7 ? 1 : 0)} MB`;
