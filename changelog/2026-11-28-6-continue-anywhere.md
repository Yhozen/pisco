---
title: Teleport a running Linux, and back in time
---
A machine's state file is now something a person can carry. In the page, **Teleport** snapshots the running Linux,
pushes the change and shows a QR code; the browser that opens it goes on from the same frame and says how many bytes
and seconds that took, while the first tab says where the machine went, with "take back" and "fork here". A timeline
along the bottom scrubs through the snapshots, showing the screen of each, and goes back to any of them; "fork into a
new tab" makes two machines that grow apart. In a terminal, `pisco run <image> --state <file or URL>` goes on from
the same file.

- **Autosave**: a snapshot every few seconds while the tab is seen and when it is hidden, so a tab closed and opened
  again goes on; only changed chunks are written (26 to 45 of 380 for the demo image).
- **The panel** says what the file is (app, image, size), its snapshots as a tree and its branches, and takes a `.db`
  dropped on the page after saying what it is; a file of another image is refused.
- **What the browser must have** (a secure context, isolation, shared memory, JSPI) is said plainly, and the
  machine's memory asks for its RAM rather than 4 GiB. A service worker adds the isolation headers when a proxy
  drops them.
- **Checked**: `tests/run.sh continue` boots Linux in headless Chrome, goes on from OPFS after Chrome starts again,
  in Node from the pushed file, and in the page again from Node's snapshot.

Still missing: the receiving page under 3 s (its 92 MB module is fetched and compiled first), and the phone leg on a
real phone.
