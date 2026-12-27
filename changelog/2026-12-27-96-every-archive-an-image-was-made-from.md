---
title: An image that is not lifted names every archive it was made from
---

An image's config says which files the app was made from. When a `cab` step reads an archive of its own (Microsoft's
runtimes are the usual case), its sha256 belongs there too, as `source.inputs`. That was written for lifted apps only.
It is there for .NET and React Native apps now. No recipe here has such a step for one of them yet, so no image of theirs
changes.
