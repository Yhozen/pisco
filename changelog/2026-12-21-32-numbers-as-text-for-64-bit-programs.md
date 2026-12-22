---
title: "More of the C runtime's text functions for 64-bit Windows programs"
---
Numbers as text (`_itoa_s`, `_i64toa_s` and their relatives, narrow and wide), `_atoi64`, `strtok_s`, `wcsncpy_s`,
`wcsncat_s`, `mbstowcs_s`, seven more for wide text, `_ftime64`, `_waccess`, `GetDateFormatA` and `CompareFileTime`.
Rise of the Tomb Raider calls three of them in the runs so far. `GetDateFormat` and `GetTimeFormat`
read the format they are given; the wide ones wrote the short US form whatever was asked for.
