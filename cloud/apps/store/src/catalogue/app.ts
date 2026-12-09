// SPDX-License-Identifier: GPL-2.0-or-later
// An app as the catalogue's index.json has it (docs/spec/catalogue.md, schema 1): the fields the pages show, by the
// catalogue's own names. A field it has and this does not name is ignored, as the spec asks of a reader.
import { Schema } from "effect";

const Text = Schema.NullOr(Schema.String);

export const Needs = Schema.Literals(["pull", "publisher", "yours", "checkout"]);

export type Needs = typeof Needs.Type;

export const Level = Schema.Literals(["plays", "starts", "builds"]);

export type Level = typeof Level.Type;

export const Input = Schema.Struct({
  id: Schema.String,
  kind: Schema.Literals(["file", "folder"]),
  file: Schema.String,
  how: Schema.Literals(["built", "publisher", "yours"]),
  sha256: Schema.NullOr(Schema.Array(Schema.String)),
  size: Schema.NullOr(Schema.Number),
  // Where its publisher has it (an input fetched for the person, with their yes).
  url: Schema.optionalKey(Schema.Array(Schema.String)),
  // The Steam app that ships it (docs/spec/recipe.md#steam): PISCO finds it in the person's Steam libraries.
  steam: Schema.optionalKey(Schema.NullOr(Schema.Struct({ app: Schema.Number, path: Schema.String }))),
});

export type Input = typeof Input.Type;

// How the launcher draws its title card (docs/spec/catalogue.md#card): a gradient of two colours, the title's ink and
// face, and a motif of ours; frame is the app's own poster.
export const Card = Schema.Struct({
  colours: Schema.Tuple([Schema.String, Schema.String]),
  ink: Schema.String,
  motif: Schema.Literals(["frame", "portals", "paint", "rocks", "chambers", "moon", "stripes", "maze", "pyramid"]),
  face: Schema.Literals(["sans", "serif", "mono", "wide"]),
});

export type Card = typeof Card.Type;

export const CatalogueApp = Schema.Struct({
  name: Schema.String,
  version: Text,
  base: Schema.String,
  platform: Schema.String,
  needs: Needs,
  image: Text,
  inputs: Schema.Array(Input),
  install: Text,
  parts: Schema.optionalKey(
    Schema.Array(
      Schema.Struct({ id: Schema.String, title: Schema.String, licence: Schema.String, home: Schema.String }),
    ),
  ),
  type: Schema.Literals(["game", "program", "test"]),
  title: Schema.String,
  subtitle: Text,
  year: Schema.NullOr(Schema.Number),
  maker: Schema.String,
  publisher: Text,
  blurb: Schema.String,
  about: Schema.Array(Schema.String),
  // What it takes from the person: keyboard, mouse, gamepad.
  devices: Schema.optionalKey(Schema.Array(Schema.String)),
  controls: Schema.Array(Schema.Struct({ keys: Schema.String, does: Schema.String })),
  saves: Text,
  get: Schema.NullOr(Schema.Record(Schema.String, Schema.Struct({ how: Schema.String, page: Text }))),
  build: Schema.NullOr(Schema.Struct({ seconds: Schema.Number, machine: Schema.String, date: Schema.String })),
  // Optional: a catalogue written before [card] has none.
  card: Schema.optionalKey(Schema.NullOr(Card)),
  needs_gpu: Schema.Boolean,
  checked: Schema.NullOr(Schema.Struct({ level: Schema.NullOr(Level), note: Text, oracle: Schema.String, date: Text })),
  measured: Schema.NullOr(
    Schema.Struct({
      date: Schema.String,
      host: Schema.String,
      machine: Schema.Struct({ cpu: Schema.String, cores: Schema.Number, os: Schema.String }),
      first_seconds: Schema.NullOr(Schema.Number),
      end_seconds: Schema.NullOr(Schema.Number),
    }),
  ),
  download: Schema.NullOr(Schema.Struct({ bytes: Schema.Number, gzip: Schema.Number, files: Schema.Number })),
  media: Schema.NullOr(Schema.Struct({ poster: Text, recording: Text })),
  play: Text,
  // Whether the builder in the page builds it (docs/building-in-the-page.md, "The apps it builds"). Optional: a
  // catalogue written before BP3 has none, and no app is offered.
  in_tab: Schema.optionalKey(Schema.Boolean),
});

export type CatalogueApp = typeof CatalogueApp.Type;

export const Apps = Schema.Array(CatalogueApp);

// The builder in the page this site publishes (/play/<pisco>/builder.json), and the bytes a first build fetches.
// Optional: a catalogue written before BP3 has none, and nothing is built in a tab.
export const Builder = Schema.Struct({ pisco: Schema.String, bytes: Schema.Number });

export type Builder = typeof Builder.Type;
