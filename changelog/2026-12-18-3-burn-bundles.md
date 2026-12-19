---
title: The Visual C++ runtime out of the installer's own redistributable
---
A `cab` step can now take files out of a WiX Burn bundle, the form of the Visual C++ redistributables since 2012
(`vcredist_x86.exe`). An installer often carries one, as GOG's do in `__redist\MSVC2012\`. The step names the DLLs
as they install, and `pisco` finds them through the bundle (`docs/spec/recipe.md#a-burn-bundles-files`):

- **Containers**: the engine's `.wixburn` section says where its cabinets are. The first holds the manifest, which
  names each payload.
- **Packages**: each `.msi` is read inside `pisco` (`crates/pisco/src/msi.rs`: the compound file, its string pool,
  its tables). `File` gives each file's name, size and sequence; `Media` gives the cabinet that holds it. The file
  is taken from that cabinet and checked against its size.
- Measured: `msvcr110.dll` and `msvcp110.dll` from BioShock Remastered's `vcredist_x86.exe` (2012, 6.5 MB), and
  `msvcp140.dll` and `vcruntime140.dll` from its 2017 one. Each has the size and sha256 that `cabextract` gives for
  the same file of the inner cabinet. A bundle, a package and a cabinet built in the unit tests check the rest.
