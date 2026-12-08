// SPDX-License-Identifier: GPL-2.0-or-later
// The worker that reads a person's file. It is given the file, says how far it is and then the fingerprint, and asks
// the network for nothing.
import { read } from "./fingerprint.ts";

addEventListener("message", (event: MessageEvent<File>) => {
  void read(event.data, (reading) => postMessage(reading));
});
