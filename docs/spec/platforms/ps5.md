# The PS5 platform: `ps5` (experimental)

**Experimental: this page may change in any pull request, without a new schema.**

`base/ps5` runs native PS5 homebrew executables (ELF type 0xFE10) against an imitation of the PS5's system libraries
([docs/ps5.md](../../ps5.md)).

## The recipe

A recipe's `[run]` is the Linux platform's: `exe` (the executable's path from `/`) and `args`. Its drive is a Linux
drive ([image.md](../image.md#files)): names tell case apart, and files keep their modes and links. A PS5 app's own
folder is `/app0`, as on the console: the folder of its package (its `eboot`, `sce_sys/` and its files) goes there.

```toml
[[input]]
id = "release"
file = "raymarch-techdemo-1.4.zip"
sha256 = "2914476ea7712027c2aeaf248546b82c55e3ec047d4a0f9789ad43ff95b53a92"

[[extract]]
kind = "zip"
input = "release"
app = "/app0"
root = "raymarch-techdemo-1.4"

[run]
exe = "/app0/eboot.elf"
```

The executable's imports are the system libraries' functions by NID, which the base answers for or not; a builder's
check of the imports by name (as for a Windows app's DLLs) does not apply. `recipes/ps5-raymarch` is the first app.
