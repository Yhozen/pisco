---
title: A zip's files keep their times
---
ezEngine's MeshRenderSample recompiled its shader cache at start: each permutation stores its sources' times, and in
our runtime every file had one fixed time, so none matched. Under Wine, with the files unzipped with their times, it
uses the cache. Now a zip step's files keep the archive's times (NTFS field, else extended timestamp, else DOS time
as UTC) as the image's tar mtimes. Other files stay at 0, and the tree digest does not include times. The hosts
answer a new `host_mtime`, and GetFileAttributesExW, FindFirstFile, GetFileInformationByHandle and `_stat64`
report the file's time.
