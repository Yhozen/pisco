// SPDX-License-Identifier: GPL-2.0-or-later
// The page's worker for a process's clock (web/clock-ticker.mjs): started by main.js with { memory, word, t0, stop }.
// A file of web/browser/, as worker.js is, so that what exports the page (tools/web-export.mjs) takes it and its import.
import { tick } from '../clock-ticker.mjs';
onmessage = (e) => { tick(e.data.memory, e.data.word, e.data.t0, e.data.stop); close(); };
