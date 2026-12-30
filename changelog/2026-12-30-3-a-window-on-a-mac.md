---
title: the native host has a window on a Mac
---
A game drawn by the native host is now played in a window of its own on macOS too, as on Windows: `pisco run vkquake --window`, once
`tools/build-native-gpu.sh` has built the add-on.

- **Full screen is the system's own**, without the Dock and the menu bar. Control+Command+F changes to a window and back, and
  Command+Q closes the game as its window's button does, so that it keeps its settings.
- **vkQuake with ray traced shadows** ran at 60 frames a second in full screen on an M1, 2880x1800.
- **Why there was none:** macOS tells of a window on a process's first thread only, and that one is Node's. It now looks after the
  window between its own jobs.

- **Rays hit the right things on Metal:** a bug of wgpu's turned some objects edge-on to every ray. PISCO works around it, and its
  test of ray queries through Vulkan prints on an M1 what it prints elsewhere.

PISCO's application for macOS does not have the native host in it yet.
