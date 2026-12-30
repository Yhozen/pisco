// SPDX-License-Identifier: GPL-2.0-or-later
// The names of a debug run's files (cloud/README.md, "Debug runs"): in an address and in the bucket.
import { Schema, SchemaTransformation } from "effect";

/** What a tester is called, in the bucket and in the list of testers. */
export const Label = Schema.String.pipe(
  Schema.check(Schema.isPattern(/^[a-z0-9][a-z0-9-]{0,31}$/, { message: 'small letters, digits and "-", 32 at most' })),
);

/** When a run began, UTC, and some chance: `20261230-141502-a1b2c3`. */
export const RunName = Schema.String.pipe(
  Schema.check(
    Schema.isPattern(/^\d{8}-\d{6}-[a-z0-9]{4,16}$/, { message: "a run's name, as 20261230-141502-a1b2c3" }),
  ),
);

const SampleName = Schema.String.pipe(Schema.check(Schema.isPattern(/^\d{6}\.json\.gz$/)));
const FileName = Schema.String.pipe(Schema.check(Schema.isPattern(/^[a-z0-9][a-z0-9-]{0,63}(\.[a-z0-9]{1,8}){1,2}$/)));

/** The file a run ends with. A run without it was cut short, or is still going. */
export const lastFile = "end.json";

/** The day a run began: the first eight digits of its name. Runs are listed by it. */
export const dayOf = (run: string): string => run.slice(0, 8);

/** One file of a run, as its sender names it. */
export const Place = Schema.Union([
  Schema.Struct({ run: RunName, kind: Schema.Literal("samples"), name: SampleName }),
  Schema.Struct({ run: RunName, kind: Schema.Literal("files"), name: FileName }),
]);

/** One file of a run, and whose it is. */
export const KeptPlace = Schema.Union([
  Schema.Struct({ label: Label, run: RunName, kind: Schema.Literal("samples"), name: SampleName }),
  Schema.Struct({ label: Label, run: RunName, kind: Schema.Literal("files"), name: FileName }),
]);

const Kind = Schema.Literals(["samples", "files"]);

/** `/runs/<run>/samples/<number>.json.gz` or `/runs/<run>/files/<name>`. */
export const Address = Schema.TemplateLiteralParser(["/runs/", RunName, "/", Kind, "/", Schema.String]).pipe(
  Schema.decodeTo(
    Schema.toEncoded(Place),
    SchemaTransformation.transform({
      decode: ([, run, , kind, , name]) => ({ run, kind, name }),
      encode: ({ run, kind, name }) => ["/runs/", run, "/", kind, "/", name] as const,
    }),
  ),
  Schema.decodeTo(Place),
);

/** A file's key in the bucket: `runs/<day>/<label>/<run>/<kind>/<name>`. */
export const BucketKey = Schema.TemplateLiteralParser([
  "runs/",
  Schema.String,
  "/",
  Label,
  "/",
  RunName,
  "/",
  Kind,
  "/",
  Schema.String,
]).pipe(
  Schema.check(Schema.makeFilter(([, day, , , , run]) => day === dayOf(run))),
  Schema.decodeTo(
    Schema.toEncoded(KeptPlace),
    SchemaTransformation.transform({
      decode: ([, , , label, , run, , kind, , name]) => ({ label, run, kind, name }),
      encode: ({ label, run, kind, name }) =>
        ["runs/", dayOf(run), "/", label, "/", run, "/", kind, "/", name] as const,
    }),
  ),
  Schema.decodeTo(KeptPlace),
);
