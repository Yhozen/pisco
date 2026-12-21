---
title: "A named pipe's server end, for a crash reporter that serves one"
---
Rise of the Tomb Raider links Crashpad into its exe. At the start, Crashpad's client makes a named pipe for the
handler process it means to start, with a security descriptor of its own. It stops the game when the pipe cannot be
made. The 64-bit runtime refused `CreateNamedPipeW`, and had none of the descriptor functions.

- **A pipe's server end**: `CreateNamedPipeW` gives a handle. No other process runs here, so no client ever opens the
  pipe. An overlapped `ConnectNamedPipe` stays pending (`ERROR_IO_PENDING`). A synchronous one fails at once
  (`ERROR_NOT_SUPPORTED`) rather than block its thread for ever. `ReadFile` and `WriteFile` find no client
  (`ERROR_PIPE_LISTENING`), and `PeekNamedPipe` answers `ERROR_BAD_PIPE`, as Wine does for a pipe still listening.
- **Security descriptors**: `ConvertStringSecurityDescriptorToSecurityDescriptorW` and `BuildSecurityDescriptorW`
  give a self-relative descriptor that `LocalFree` frees, with no owner, group or lists. This machine checks no
  access, so the lists would change nothing. `BuildExplicitAccessWithNameW` fills its structure as Windows does.
- **`tests/run.sh win64api`** checks the descriptors and both kinds of pipe in 4 more lines. Crashpad now gets as far
  as starting its handler, which fails (`OpenProcess`: access denied), and the game goes on without it.
