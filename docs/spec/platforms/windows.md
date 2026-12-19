# The Windows platforms: `windows-x86`, `windows-x64`, `xbox-series`

Stable. Three bases, one way of naming files and starting an app: `base/windows-x86` (32-bit Windows desktop of the
2000s, as Windows XP SP3), `base/windows-x64` (64-bit Windows desktop, as Windows 10) and `base/xbox-series` (the
GDK's console build, whose kernel is a Windows one).

## `[run]`

| Key | Type | Required | Means |
|---|---|---|---|
| `exe` | string | yes | the program the app starts with: `C:\...\x.exe` |
| `display` | string | no | the screen: its size, `<width>x<height>` (a full-screen app's mode, a window's client area), and its refresh, `@<hz>` (60 when not said; what `[quirks] vsync = "forced"` waits for) |
| `args` | list of strings | no | its command line after the program's name |

## The drive

- One drive, `C:`. Paths in a recipe are written `C:\...`; on the drive they are relative to `C:\`.
- Names are matched without regard to case (ASCII), as Windows does; a name keeps the case it was placed with.
- Files have no modes and no links: every layer's file is a plain file.
- The base's layer holds `C:\WINDOWS` (with a placeholder in `system32` for every DLL the base answers for) and the
  user's folders; its own page in `bases/` lists them ([base.md](../base.md)).
- The app's folder (`{app}`) is the folder of `run.exe` unless the first extract step says otherwise. Its working
  folder at start is that folder.
- What the app writes is kept by the host, apart from the image, keyed by the app's `name`.

## Text

`[files]` are written with CR LF line ends. The registry's values are the base's, then the recipe's (which win),
matched without regard to case. A key exists when a value is in it or below it, and its subkeys are the keys of
the values below it, listed by name; every other key is missing. `base/windows-x86` and `base/windows-x64` read the
same registry.

## The version of Windows

`base/windows-x86` tells an app the version of Windows that the registry key
`HKLM\Software\Microsoft\Windows NT\CurrentVersion` names: `CurrentVersion` (`"<major>.<minor>"`),
`CurrentBuildNumber` and `CSDVersion` (the service pack: its text, and its number from the first digits in it).
`GetVersionEx`, `GetVersion` and `VerifyVersionInfo` answer from those values, so an app that reads the key and an
app that asks the functions are told the same. The base's values are Windows XP SP3 (5.1, build 2600); a recipe for
an app that needs a later Windows sets the key in its `[registry]`. Without the key the answer is Windows XP SP3.

`base/windows-x64` and `base/xbox-series` do not read the key for this: their functions answer Windows 10.
