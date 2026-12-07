# SPDX-License-Identifier: GPL-2.0-or-later
# usage: zip-times.py <archive.zip> <folder it was unpacked into>
# Sets each unpacked file's modification time from the archive's NTFS extra field (0x000a, a FILETIME in UTC), in whole
# seconds, as `pisco build` keeps them (crates/pisco/src/build.rs, zip_time). Info-ZIP's unzip takes the DOS time and
# reads it as local time; ezEngine's release was zipped at UTC+2, so on a machine at UTC every file is 2 hours newer
# than the release's shader cache says, and the engine compiles its shaders again at run time. Files the archive does
# not have, and entries without the field, are left as they are. Only Python's standard library.
import os, struct, sys, zipfile

def ntfs_mtime(extra):
    at = 0
    while at + 4 <= len(extra):
        tag, size = struct.unpack('<HH', extra[at:at + 4]); body = extra[at + 4:at + 4 + size]
        if tag == 0x000a:
            b = 4   # 4 reserved bytes, then attributes: tag, size, value
            while b + 4 <= len(body):
                atag, asize = struct.unpack('<HH', body[b:b + 4])
                if atag == 1 and asize >= 24: return struct.unpack('<Q', body[b + 4:b + 12])[0] // 10**7 - 11644473600
                b += 4 + asize
        at += 4 + size
    return None

archive, dest = sys.argv[1:3]
done = without = 0
for entry in zipfile.ZipFile(archive).infolist():
    path = os.path.realpath(os.path.join(dest, entry.filename))
    if entry.is_dir() or not path.startswith(os.path.realpath(dest) + os.sep) or not os.path.isfile(path): continue
    t = ntfs_mtime(entry.extra)
    if t is None: without += 1; continue
    os.utime(path, (t, t)); done += 1
print(f'{done} files set, {without} without an NTFS time')
