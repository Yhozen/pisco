---
title: Reserving memory, and committing it in pieces
---
`VirtualAlloc` now reserves an address range without committing it, commits and decommits it a page at a time, and
`VirtualQuery` says which pages are which, as Windows does. Engines that reserve a big range up front and commit it
as they go see what they expect. A 12 GiB reservation committed in pieces answers as it does under Wine, in about
100 MiB of memory.

- a page committed again after a decommit reads zero
- a decommitted page is not handed back to the system: WebAssembly has no way to do that yet
- a 64-bit app built as wasm32 can now reserve 2 GiB or more at once (3 GiB checked)
