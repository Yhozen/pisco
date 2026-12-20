---
title: BioShock Remastered starts and loads sooner, as a call by address costs less
---
The game unpacks its menus' pictures one byte at a time, and each byte makes seven calls through a pointer: 876
million calls before its first frame. Each went through two functions of the runtime.

- **A call by address looks first in the table of the targets found last**, in one function. Every app has this.
- **32-bit programs: a call into a DLL that is lifted with the app names its function**, as 64-bit programs' do, for as
  long as the import slot holds that function's address.
- **A DLL freed and loaded again can call its imports.** Its import slots held what the file has in them, so its first
  call to another DLL or to Windows ended the app.

`tests/run.sh calls` and the DLL tests of `win32` and `node` check these: slots the app changes itself, imports by
ordinal, a DLL loaded by its first call, four threads that share the table, and wrong pointers.
