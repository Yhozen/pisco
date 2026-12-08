// SPDX-License-Identifier: GPL-2.0-or-later
// node --import ./tests/loaded.mjs ...: every module Node loads, on the main thread and in every worker (they inherit
// --import), is written to the file PISCO_LOADED names, one URL a line. tests/run.sh microvm uses it to check that a
// run asks for no state code unless it is given a state file (web/state-node.mjs).
import { registerHooks } from 'node:module';
import fs from 'node:fs';
const log = process.env.PISCO_LOADED;
if (log) registerHooks({ load(url, context, next) { fs.appendFileSync(log, url + '\n'); return next(url, context); } });
