// SPDX-License-Identifier: GPL-2.0-or-later
// The release the pages were made with: vite.config.ts reads it (read.ts) and puts it here.
import { Option, Schema } from "effect";
import { Release } from "./release.ts";

// Null when it could not be read: in the tests, and in a development server with no network.
export const release: Release | null = Option.getOrNull(
  Schema.decodeUnknownOption(Schema.fromJsonString(Release))(import.meta.env.VITE_PISCO_RELEASE),
);
