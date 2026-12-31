-- SPDX-License-Identifier: GPL-2.0-or-later
-- Who may send debug runs. key_hash is the sha256 of a tester's key, in hexadecimal: the key itself is nowhere but with them.
CREATE TABLE testers (
  label    TEXT PRIMARY KEY NOT NULL,
  key_hash TEXT NOT NULL UNIQUE
);
