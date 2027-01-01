# The Windows platforms: `windows-x86`, `windows-x64`, `xbox-series`

Stable. Three bases, one way of naming files and starting an app: `base/windows-x86` (32-bit Windows desktop of the
2000s, as Windows XP SP3), `base/windows-x64` (64-bit Windows desktop, as Windows 10) and `base/xbox-series` (the
GDK's console build, whose kernel is a Windows one).

## `[run]`

| Key | Type | Required | Means |
|---|---|---|---|
| `exe` | string | yes | the program the app starts with: `C:\...\x.exe` |
| `display` | string | no | the screen: its size, `<width>x<height>` (a full-screen app's mode, a window's client area), and its refresh, `@<hz>` (60 when not said; what `[quirks] vsync = "forced"` waits for) |
| `args` | list of strings | no | its command line after the program's name, one string an argument: the app's own parser (`CommandLineToArgvW`, the C runtime's) gives them back as they were, with their spaces, quotes and backslashes |

## The drive

- One drive, `C:`. Paths in a recipe are written `C:\...`; on the drive they are relative to `C:\`.
- Names are matched without regard to case (ASCII), as Windows does; a name keeps the case it was placed with.
- Files have no modes and no links: every layer's file is a plain file.
- The base's layer holds `C:\WINDOWS` (with a placeholder in `system32` for every DLL the base answers for) and the
  user's folders; its own page in `bases/` lists them ([base.md](../base.md)).
- The app's folder (`{app}`) is the folder of `run.exe` unless the first extract step says otherwise. Its working
  folder at start is that folder.
- An app is told its folder is `C:\title`, its current directory at the start, and `..` goes no higher from there: a
  relative name that climbs out of the folder is in it. A relative name and what `GetFullPathName` makes of it are the
  same file. A name that starts with a separator is not: it is opened in the app's folder, and its whole form is on C:.
- **From a folder, without an image** (a host's own option, for a program under work): the folder of the exe is the
  app's folder. When the exe lies below its game's root (`G1R\Binaries\Win64\x.exe`) and reads the folders beside its
  own, a host is told the root (`SW_ROOT` in Node and `tools/run-chrome.mjs`, `&root=` for the page). The root is then
  `C:\Game`, or what `SW_EXE` (the exe's path on `C:`) leaves of itself above the exe's place; `C:\WINDOWS` is the
  root's `WINDOWS`, if it has one, and `C:` holds nothing else. The app's folder, its module's path and what is kept
  are an image's whose `run.exe` is that path. One thing is not: the current directory at the start is the exe's
  folder by its own name (`SW_CWD`), as Windows starts a program, so `..` climbs from there. An app of an image that
  climbs before it calls `SetCurrentDirectory`, or that is started in another folder than its exe's, says it in its
  recipe (`run.cwd`), and the host sets `SW_CWD` to it.
- What the app writes is kept by the host, apart from the image, keyed by the app's `name`: [What is kept](#what-is-kept).

## What is kept

An app's drive is the image's, and what the app writes lies over it for one run. Of that, a host keeps these files
for the next run, for an app of `base/windows-x86` or `base/windows-x64`:

| Where | What is kept |
|---|---|
| the app's folder | the files the app made or changed there |
| the folder the app is started in | the same, when the recipe names one (`run.cwd`; without an image, `SW_CWD`) and it is not a drive's root: a game whose exe lies in `bin\` may keep its saves beside it. The files of the image there that the app rewrites are kept as well, whole, large ones too, as in the app's folder. A folder the app moves to later (`SetCurrentDirectory`) is not kept for that |
| the user's folders | the files the app made or changed below `C:\Documents and Settings\` (`base/windows-x86`: the profile `player`, and `All Users`), below `C:\Users\` and below `C:\ProgramData\` (`base/windows-x64`). The shell's folders (`SHGetFolderPath`, `SHGetKnownFolderPath`: application data, local application data, documents, the desktop, saved games, the common application data) and the profile the environment names (`USERPROFILE`) are all there, so a game's saves and settings are kept wherever among them it puts them |
| `S:\` | every file |

Nothing else is: not the rest of `C:` (`C:\WINDOWS`, `C:\Program Files`), not `T:\`, and not a temporary file: the
folder `GetTempPath` and the environment (`TEMP`, `TMP`) name is outside the user's folders, and a profile's own
`Local Settings\Temp` and `AppData\Local\Temp` are left out of them.

- **When.** A file is kept, whole, when the app closes it after opening it for writing, when the app renames it
  or a folder above it (under its new name; the old name is kept no longer), and at the process's end when it is
  still open. A file renamed onto its own name is kept as it was. A file the app deletes is kept no longer, whether
  by its name or with its handle (`FILE_FLAG_DELETE_ON_CLOSE`, `FileDispositionInfo`). The app does not wait for the
  host: a host may store the file after the call returns.
- **When it cannot be kept** (the browser's storage is full), the app is not told: it has gone on. The page tells the
  player, in a line over the picture that stays, in full screen too, until the file is stored. It tries again before
  the next thing the app writes or removes, and once by itself 20 seconds later. The file kept before stays as it was.
- **Whole or not at all.** A host must not leave part of a file: when a run ends while a file is being stored (the
  tab is closed, the process is stopped), the next run finds the file as it was kept before, or not at all if it
  never was. The page writes a file to OPFS through a writable stream, which replaces the file when it is closed;
  Node writes beside the file and renames. Two files of one save are not stored together: the one may be new and
  the other old.
- **At the start** the host names the kept files, with their sizes and times. A kept file's bytes stay with the
  host: the app's reads are answered from there ([host.md](../host.md): `store_read_at`; small reads from 64 KiB asked
  at once for the open file), and the
  file is copied into the app's memory only when the app opens it for writing without emptying it, or renames it
  or a folder above it (`store_read`). When the app's memory has no block for its bytes the host is not asked: the
  open or the rename fails (`ERROR_NOT_ENOUGH_MEMORY`) and the file stays as it is kept; it can still be read. So a
  game's many saves cost a 32-bit program no memory for being listed. Node reads from the
  `SW_SAVES` folder, as the file is then: nothing else should write there while the app runs. The page holds the
  bytes itself, once, outside the app's memory.
- **Its time.** A kept file has the time the host stored it, which is when the app closed or renamed it ([host.md](../host.md):
  `store_time`): in the page the time of its file in OPFS, in Node the time of its file in the `SW_SAVES` folder. A
  game compares its settings' time with its defaults' and calls an older one out of date. A host that keeps no time
  (`SW_STATE`, `&state=`) answers 0, and the file has the time the runtime gives a file of no time. A time the app
  sets itself is not kept.
- **What is not kept:** a folder by itself (a kept file's folders are there, an empty folder the app made is not),
  and the deletion of a file of the image (it is there again in the next run).

## Text

`[files]` are written with CR LF line ends. The registry's values are the base's, then the recipe's (which win),
matched without regard to case. A key exists when a value is in it or below it, and its subkeys are the keys of
the values below it, listed by name; every other key is missing. `base/windows-x86` and `base/windows-x64` read the
same registry.

`CharLowerW`, `CharUpperW`, `CharLowerBuffW` and `CharUpperBuffW` change ASCII's and Latin-1's letters, as
`LCMapString` does here. U+00FF, whose capital is outside Latin-1, stays as it is, and so does every letter outside
Latin-1, though Windows changes those. The C runtime's `_mbspbrk` goes byte by byte: the ANSI
code page is 1252 in `base/windows-x86` and 65001 (UTF-8) in the 64-bit bases, and the C runtime takes no byte of
either for the first of two.

`MultiByteToWideChar` and `WideCharToMultiByte` read UTF-8 (65001) as Windows does: what is broken is U+FFFD, or an error
when the program asks for one, and what follows it stays. In a 64-bit base every other page, also one named by its number,
is what the A functions read and write: UTF-8, where a byte that is none is a Latin-1 letter by itself. Windows gives a named
page's own bytes there. In `base/windows-x86` every other page is Latin-1, one byte a letter; one it lacks is `?` or the
caller's own, never a similar one (Windows puts `A` for U+0100). In a 64-bit base a surrogate pair written as two halves of three
bytes each, as the A functions' text has them, is read as the pair, also as 65001 and with `MB_ERR_INVALID_CHARS`: Windows gives
U+FFFD there, or the error. `WideCharToMultiByte` tells the caller whether a letter was replaced, in every page.

`wsprintfW` and `wsprintfA` are user32's formatter, not the C runtime's, with its rules: at most 1,024 characters, and converted text
(`%S`, `%C`) that does not fit in what is left, its width counted, ends the whole text. `%C` of `wsprintfA` writes one byte, as Windows
does: 1252's, and `?` for a letter 1252 lacks, never a similar one. **Known limit:** a number cut at the 1,024 loses its last digits;
Windows loses its first.

**Known limit: a file's name with an accent, in a 32-bit program that makes the name's bytes itself.** The A functions of
files pass a name's bytes on as they are, and names are kept as UTF-8. Measured in `base/windows-x86` with a file
`CreateFileW` made as `café.dat`: `WideCharToMultiByte(CP_ACP)` gives `63 61 66 e9`, and `CreateFileA` does not find that
(error 2); `FindFirstFileA`'s own name for it, `63 61 66 c3 a9`, opens. Windows opens the first. No app is known to need it.
A way to mend it, not tried: in `rt/vfs.c`, where the names of all these functions arrive (a W function's always as UTF-8), look
again for a name that is not found and is no UTF-8, with each byte as a Latin-1 letter. Until then `wsprintfA` writes wide text (`%S`, `%ls`) as UTF-8 in every
base, where Windows writes the ANSI code page, so that a name made with it is found.

`base/windows-x64` has one locale, US English, for the user and the system (`GetUserPreferredUILanguages`,
`LCIDToLocaleName`, `LocaleNameToLCID`), and the invariant one. Any other name or id is one it does not know
(`ERROR_INVALID_PARAMETER`), though Windows knows it.

A file the C runtime opens is in text mode unless its mode has `b` (`fopen`), its flags have `_O_BINARY` (`_open`), or
`_fmode` says binary (`_set_fmode`, `__p__fmode`) and neither says text. In text mode a line feed is written as CR LF,
CR LF is read as a line feed, and Ctrl-Z (0x1A) read is the end of the file; positions are the file's. The mode belongs
to the descriptor: a stream, `_read` and `_write` on it share it, `_dup` and `_dup2` copy it, `_fdopen` keeps it, and
`_setmode` changes it and returns the one before. The host's standard streams are never translated, whatever `_setmode`
says. UTF-8 (`_O_U8TEXT`, `ccs=UTF-8`) is text mode like any other; UTF-16 (`_O_U16TEXT`, `_O_WTEXT`, `ccs=UTF-16LE`,
`ccs=UNICODE`) is read and written as it is, without translation. A byte order mark is neither written nor looked for,
and no encoding is converted. A Ctrl-Z at the end of a file opened to append (`a+`) is not taken away.

## The registry

What an app changes under `HKEY_CURRENT_USER` is there in its next run, in both bases: many programs keep their
options there.

- **What is kept:** how `HKEY_CURRENT_USER` differs from what the app is given: a value the app wrote, a key it made, a
  value or a key it deleted. A value written as the app was given it is no difference and is not kept: a later image
  that gives another value then shows its own. What the app writes under another root (`HKEY_LOCAL_MACHINE`) is there
  for the run only.
- **Types:** `REG_DWORD`, `REG_SZ`, and `REG_EXPAND_SZ`, which is read back as `REG_SZ`. A value of another type is not
  taken at all, for the run either: the call succeeds and `SW_TRACE` logs `not kept`.
- **The order at the start:** the base's values, the recipe's (`SW_REGISTRY`), then what was kept, which wins. What
  was deleted stays deleted.
- **When.** One second after the app's last change, ten after its first one that is not yet kept at the latest; in
  `RegFlushKey`; and at the process's end. On a virtual clock the seconds are that clock's. As with a file, a host
  may store it after the call returns. A run stopped from outside (a closed tab) loses what it changed after that.
- **Where.** With the app's other kept files and by the same calls ([host.md](../host.md): `store_save`), as one file,
  `registry/current-user.txt`: in Node `@registry/current-user.txt` in the `SW_SAVES` folder. So it is stored whole or
  not at all, a store that fails is handled as a file's is ([what is kept](#what-is-kept)), and it goes when the
  app's saves are removed. No path of the app's leads to it. A host that keeps nothing (Node without `SW_SAVES`)
  leaves every run as the first.
- **Its text**, a line each after the line `pisco registry 1`, with tabs between the fields: `set`, key, name, `dword`
  or `sz`, value; or `deleted`, key, name. A tab, a line end, a carriage return and a backslash in a
  field are written `\t`, `\n`, `\r` and `\\`. A key that was made and holds nothing has its default value (an empty
  name), `dword` 0. A file that begins otherwise is left out, with a line in the log.
- `RegDeleteKey` deletes a key with its values, and refuses one that has subkeys (`ERROR_ACCESS_DENIED`).

`fixtures/registry-kept` checks it at 32 and 64 bits (`tests/run.sh registrykept registrykeptgfx`).

## The version of Windows

`base/windows-x86` tells an app the version of Windows that the registry key
`HKLM\Software\Microsoft\Windows NT\CurrentVersion` names: `CurrentVersion` (`"<major>.<minor>"`),
`CurrentBuildNumber` and `CSDVersion` (the service pack: its text, and its number from the first digits in it).
`GetVersionEx`, `GetVersion` and `VerifyVersionInfo` answer from those values, so an app that reads the key and an
app that asks the functions are told the same. The functions' A and W forms answer alike, in both desktop bases. The base's values are Windows XP SP3 (5.1, build 2600); a recipe for
an app that needs a later Windows sets the key in its `[registry]`. Without the key the answer is Windows XP SP3.
The functions take no memory from the app's heap: a C runtime asks for the version before its first block.

`base/windows-x64` and `base/xbox-series` do not read the key for this: their functions answer Windows 10.
`base/windows-x64` says 10.0, build 19045, a workstation with no service pack, wherever an app looks:
`GetVersionEx`, `GetVersion`, `RtlGetVersion`, `VerifyVersionInfo`, the PEB's version fields, and its registry's
`CurrentMajorVersionNumber`, `CurrentMinorVersionNumber` and `CurrentBuildNumber`. It answers as Windows 10 answers
an app whose manifest names Windows 10; one that does not would be told 6.2, build 9200 there. That case is not
modelled. `RtlGetVersion` succeeds whatever size the app's structure says, as Windows 11 does for sizes up to 284: the
version and an empty name are written, and the service pack, suite and product only for 284. Metro Exodus says 156.

`version.dll` reads a file's version resource from the app's drive, in both desktop bases.

## The network

There is none beyond the app itself. What it sends from one of its own sockets to another does arrive, in every
Windows base: a game whose client and server are one process plays over it.

- **Datagrams (UDP) to `127.0.0.0/8`** go into the queue of the app's socket bound to that port, whole and in order: the one
  bound to that address, else the one bound to any. `getsockname` says the address it is bound to (`0.0.0.0`: any), and `WSAEINVAL`
  before it is; `gethostbyname` says `127.0.0.1` for every name ([below](#names) for `getaddrinfo`). `SO_RCVBUF` bounds the queue (64 KiB when not set): what does not fit
  is lost, as on Windows. `select`, `WSAPoll`, `FIONREAD` and `FD_READ` tell of what waits; `MSG_PEEK` leaves it there;
  a buffer too small takes the start and says `WSAEMSGSIZE`, as does one of more than 65,507 bytes sent.
- `select` and `WSAPoll` wait for their time-out, and a datagram that arrives ends the wait. On a virtual clock it is told when the
  time has passed. A wait with no time-out does not wait: it answers at once.
  `select` with no socket in any set is `WSAEINVAL`, and with a closed one `WSAENOTSOCK`.
  One closed while it waits is readable, `WSAENOTSOCK` in the except set, and `POLLNVAL` for `WSAPoll`. A time-out below 0 is none.
- Sent anywhere else, a datagram goes nowhere, and the call succeeds. So it is with a port on `127.0.0.1` that nobody has;
  Windows then ends the sender's next receive with `WSAECONNRESET`, and here it hears nothing.
- An address and port are one socket's: another's bind is `WSAEADDRINUSE`, unless both have `SO_REUSEADDR`
  (`WSAEACCES` when only the second has it). IPv6 has ports of its
  own, and no datagram arrives there. Port 0 is one from 49152 on.
- A receive that blocks waits for a datagram: for ever, for `SO_RCVTIMEO`'s time (`WSAETIMEDOUT`), or until another thread
  closes the socket (`WSAEINTR`).
- **A connection (TCP) to an app's own socket that listens** on `127.0.0.0/8` or on `::1` is made, both sides at once: the
  listener's waits to be accepted, as many as `listen` allows. What one side sends the other reads in order; a side takes
  64 KiB before its reader must read, and a send that blocks waits for room. `recv` gives 0 once the other side shut down or
  closed. One that closed with bytes unread broke off: `WSAECONNRESET`. An IPv6 socket meets IPv6 ones only.
- `select`, `WSAPoll` and the events (`FD_ACCEPT`, `FD_CONNECT`, `FD_READ`, `FD_WRITE`, `FD_CLOSE`) tell of streams as Windows
  does: one that is not connected can be neither read nor written.
- Where nobody listens, `connect` is refused (`WSAECONNREFUSED`), and at once: Windows tries for two seconds. A socket that
  does not block says `WSAEWOULDBLOCK` for a loopback address, and `select`'s except set and `SO_ERROR` tell how it went. For
  any other address it is refused at once, whether it blocks or not. A socket of datagrams cannot be connected: it is refused too.
- A connected stream's send or receive with an `OVERLAPPED` stops the app with a message: it is not implemented. `AcceptEx` is a
  stub.
- A send or a receive given an `OVERLAPPED` ends at once and sets its event; a completion port gets no packet for it,
  and a completion routine is not called. With
  nothing to read, a receive does not stay pending: `WSAEWOULDBLOCK` on a socket that does not block, and one that blocks
  waits first, as above.

### Names

`getaddrinfo` answers what needs no server as Windows does: an address written as one, `localhost` (`::1`, then `127.0.0.1`), and
no name at all (this computer, or any address of it with `AI_PASSIVE`). Every other name is not found (`WSAHOST_NOT_FOUND`), the
computer's own (`gethostname`: `pisco`) too. A service is a number, `http` or `https`: there is no list of services.
`tests/run.sh streams` compares this section's connections and names with Windows 11.

### Other parts of it

In `base/windows-x64`: WinINet has no connection and resolves no name, WinHTTP has no proxy, no other
computer's name is found, there is no network adapter (`GetAdaptersInfo` and `GetAdaptersAddresses` say
`ERROR_NO_DATA`), a ping reaches nothing (`IcmpSendEcho`: `ERROR_NETWORK_UNREACHABLE`), and the Network List Manager (COM's class
`dcb00c01-570f-4a9b-8d69-199fdba5723b`, `INetworkListManager`) is there, as since Windows Vista, and says that the
computer is connected to no network and not to the internet. Those answers are successes, as on Windows without a
connection: an app may take one that fails for "connected".

- Not answered of the Network List Manager: its lists of networks and connections, the simulated profile's two methods
  and `IDispatch`'s four (a call by name). They are `E_NOTIMPL`. It has no connection points, so it tells of no
  change, and no `INetworkCostManager`: `E_NOINTERFACE`, which `SW_TRACE` shows with the interface's id.
- A socket's event (`WSACreateEvent` and its kin) is an event object of the system, reset by hand:
  `WaitForMultipleObjects` takes it too. `WSAEventSelect` makes the socket one that does not block. A stream's
  events are said above. A datagram socket's are `FD_WRITE`, at once, and `FD_READ` when a datagram waits: as it arrives, after a read
  that leaves one, and when the event is asked for and it was not told before.
- secur32's `InitSecurityInterfaceA` gives its table of functions, as libcurl takes it at its start. No server is reached to sign
  in to, and each function stops by its name.
- crypt32's certificate stores open and are empty, the system's too: no certificate is found (`CRYPT_E_NOT_FOUND`).
- A network call the base does not have (WinINet's `InternetAttemptConnect`) is a stub like any
  other: it is said in the log, `SW_STRICT` stops there, and else its 0 can read as a success.
- `base/windows-x86` is Windows XP, which has no Network List Manager: the class is not registered.

`base/windows-x86` has the classes of DirectSound (with its library `dsound`), DirectInput 8 (with `dinput8`) and WMI's
locator. A COM class a base does not have is `REGDB_E_CLASSNOTREG`. `base/windows-x64` says it in the log once for each class,
by its whole id; `SW_TRACE` shows each later time with the count.

## Services

The service control manager (`OpenSCManager`) can be asked by a program without an administrator's rights, and has no service: any
name is `ERROR_SERVICE_DOES_NOT_EXIST`, those of Windows itself too. To make or change one is `ERROR_ACCESS_DENIED`.

## GOG Galaxy

An app's own `Galaxy64.dll` can run as shipped (SDK 1.139.2 does: Metro Exodus), with no library and no `[dll]` line. It is told what
is so here: no client's service is installed, nobody listens on its port of this computer, and no network. It says by itself
that nobody is signed in. Or the base answers for it:

The library `galaxy` of `base/windows-x64` answers for `galaxy64.dll` as GOG's SDK does on a PC without the Galaxy client:
nobody is signed in, a sign-in fails, and what needs a user is refused. It says nothing about ownership.

- An app finds the DLL by its import table or by `LoadLibrary`, with any path. Without the library, or for another name
  (`galaxy64_x.dll`), `LoadLibrary` fails with error 126.
- The methods' places in the SDK's interfaces changed between its versions. The library takes them from the file version of
  the app's own `Galaxy64.dll`: the first one `LoadLibrary` was given a path to, else the one beside the exe. It reads
  nothing else of that file. Versions 1.139.2, 1.150 and 1.152.10 are known, and a later one is taken to be as 1.152.10; without a
  file, or without a version in it, it is 1.152.10. Another version stops the run at `Init`, with its number.

## A program beside the exe

A 32-bit app's `CreateProcessA/W` starts a program that is in its exe's folder and has a module made of it beside it
(`<name>.exe.wasm`), in Node. It runs in a worker of its own with a memory of its own, with the command line and the current
folder it was given, while its parent goes on. The process's handle is signalled when it ends: the waits take it, and
`GetExitCodeProcess` gives `STILL_ACTIVE` (259), then its exit code. A process's number is 4 for the first and 4 times its
number for the next ones. The first thread's handle waits as the process's does.

Anything else is refused, and said in the log: a program that is not there, is in another folder or has no module is not
found (error 2), and no program of the computer is ever started; `CREATE_SUSPENDED` and other flags, and an environment of
its own, are `ERROR_NOT_SUPPORTED` (50); `TerminateProcess` of a started program is `ERROR_ACCESS_DENIED` (5).
Handles are not inherited, the processes share no memory, events or pipes, and what one writes to files, the other does not see. A started program draws, sounds and hears nothing, and ends with the first process. A
page starts none.

## Steam

The library `steam` answers for `steam_api.dll` (`base/windows-x86`) and `steam_api64.dll` (`base/windows-x64`), for a game that will not start without it
([recipe.md](../recipe.md#a-game-that-asks-steam)).

- `SteamInternal_SteamAPI_Init` (what the headers' `SteamAPI_Init` calls) asks the host ([host.md](../host.md#steam)).
  With the Steam client's yes it returns 0, and otherwise 1 with a text that says so. An older DLL's own `SteamAPI_Init`
  asks the same question, and returns true or false. After a no the game does what it does where Steam did not accept
  it. A `steam_appid.txt` beside the game is not read.
- `SteamAPI_RestartAppIfNecessary` asks the host too, about the image's app and not the one the game gives. It returns
  false (no need to) only with a yes, and starts nothing.
- After a yes it is as offline. `ISteamUser::BLoggedOn` is false and the user's id is 0. Achievements and statistics,
  Steam's cloud, the overlay and its screenshots do nothing, and each call says it failed. No Workshop item is asked for,
  and no crash is reported. No packet comes or goes. A lobby, a leaderboard or a player's statistics asked for is a call that failed.
- An older DLL has a function for each interface (`SteamUser()` and its like), which gives NULL before a yes. Which version
  it gives, only that DLL knows. So the game's own `steam_api.dll` must stay beside the exe in the image: its bytes are
  read for the one name of a version (`SteamUser017`), and nothing else of it is used. No such file, no name in it, or two
  names stops the run.
- Each version of an interface has its own table, with the methods the games so far call. Another version, or another
  method, stops the run with its name. So does a function of the DLL the library does not have, and any function of
  Steam's in an app without the library ([host.md](../host.md#steam)).
- Only a program that imports the DLL gets the library. One that loads it itself (`LoadLibrary`) is told there is no such
  DLL, and nothing is asked: what it does then is what it does on Windows without the DLL.

| Game | SDK | Interfaces |
|---|---|---|
| Shadow Warrior Classic Redux | 1.62 | `SteamUser023`, `SteamFriends017`, `STEAMUSERSTATS_INTERFACE_VERSION013`, `STEAMREMOTESTORAGE_INTERFACE_VERSION016`, `STEAMUGC_INTERFACE_VERSION020`, `SteamUtils010` |
| Duke Nukem 3D: Megaton Edition | of 2014 | `SteamUser017`, `SteamFriends014`, `STEAMUSERSTATS_INTERFACE_VERSION011`, `STEAMREMOTESTORAGE_INTERFACE_VERSION012`, `STEAMUGC_INTERFACE_VERSION002`, `SteamUtils007`, `SteamNetworking005`, `SteamMatchMaking009` |
| Super Hexagon | of 2013 | `SteamUser017`, `SteamFriends014`, `STEAMUSERSTATS_INTERFACE_VERSION011`, `STEAMREMOTESTORAGE_INTERFACE_VERSION012` |
| Volgarr the Viking | of 2015 | `SteamUser018`, `SteamFriends015`, `STEAMUSERSTATS_INTERFACE_VERSION011`, `STEAMSCREENSHOTS_INTERFACE_VERSION002` |
| World of Goo (`base/windows-x64`) | 1.62 | `SteamUser023`, `SteamUtils010`, `STEAMUSERSTATS_INTERFACE_VERSION013`, `STEAMAPPS_INTERFACE_VERSION008` |

`base/windows-x64` answers for `steam_api64.dll` in the same way, for recent SDKs only: the functions of an older DLL are not
there. The game's language is English: Steam is not asked for it. A callback can be registered, and none comes.
`SteamAPI_RestartAppIfNecessary` may be a game's only check there; after its no the game ends, and nothing starts it again.

## Random numbers

An app's random numbers come from one generator of the base, never from the host: the C runtime's `rand_s`, and
advapi32's `RtlGenRandom` (`SystemFunction036`) and `CryptGenRandom`, in both Windows bases, and in
`base/windows-x64` bcrypt's `BCryptGenRandom`. It answers `SW_RANDOM`'s
values first (a session's `random`), then those of a generator seeded by `SW_SEED` (default 1). So a run can be
repeated, and set against Wine's. They are repeatable by design and not for secrets: a key, a token or an id an app
makes from them is the same in each run with the same seed. The functions answer as Windows does otherwise: `TRUE`,
and the bytes asked for written; `CryptGenRandom` with a provider `CryptAcquireContext` did not give fails
(`NTE_BAD_UID`).

## The processors

An app is told it runs on the processors its recipe says, `cpu.processors`, one when the recipe says nothing; never
the host's own count, so that an app does the same on every host. `GetSystemInfo` and `GetNativeSystemInfo` (the
number and the mask), `GetProcessAffinityMask`, `SetThreadAffinityMask` (the mask before; a mask with none of these
processors is refused) and `GetActiveProcessorCount` say it. The number changes what the app is told and nothing of
how it runs: each thread of the app is a thread of the host, on whatever processor the host gives it.

A recipe's `[quirks] one_processor = true` changes how a 32-bit app runs too: its threads take turns, as on one
processor. A thread gives up its turn while it is in a call of the system, a wait or any other, and nowhere else. While
others wait it takes the turn back until it has had it for a millisecond, and then the one that waited longest has it.
So an app's own lock made of a plain read and a plain write holds, which on one processor fails about never and on
several now and then. A thread that waits for another in a loop with no call in it would wait for ever.
`tests/run.sh oneprocessor` checks it.

`GetLogicalProcessorInformationEx` and `GetLogicalProcessorInformation` say what the processors are to each other: each
is a core of its own, all are one package, one NUMA node and one group, and the caches are those of the processor
`CPUID` names (32 KiB of data, 32 KiB of instructions and 256 KiB for each core, 12 MiB for all). A buffer too small, or
none, fails with `ERROR_INSUFFICIENT_BUFFER` and the size it takes; a kind a later Windows added fails with
`ERROR_INVALID_PARAMETER`. A program that counts its cores this way counts the recipe's.

An app made for several processors may not work on one. BioShock Remastered starts its four task threads only when
it is told of more than one, hands a task to them all the same when its first level starts, and waits for that task
for ever: its recipe says four.

## Order between threads

On an x86 processor every thread sees another's stores in their order, and no load takes effect before an earlier one.
Compilers count on it: `flag.store(1, std::memory_order_release)` is a plain `mov`. The hosts' processors may be ARM ones,
which keep no such order for plain loads and stores. What an app gets:

- An instruction with a `lock` prefix and an `xchg` with memory are atomic and in order with all others. So is what the
  system does for threads: events, critical sections, slim locks, `Interlocked` lists.
- **A 64-bit program or DLL that lists its ordered instructions** has them in order: a load that is listed takes effect before
  what follows it, a store after what comes before it. Visual C++ writes the list for `volatile` and `std::atomic`
  accesses into x64 images by default since Visual Studio 2019 16.10 (`/volatileMetadata`): the load configuration's
  `VolatileMetadataPointer`. The build says how many it found.
- **A 64-bit program that marks its atomic loads and stores** has them in order too: a `mov` to or from memory with a DS
  segment prefix (`3E`), which does nothing in 64-bit code. It is for a program built from source whose compiler
  writes no list (Rust's, MinGW's). The build says how many it found.
- **Any other plain load or store** has no order to rely on: a 32-bit program's, one built earlier or by another compiler, and code of a
  listed program that its list does not cover. Such a program may, rarely, see a flag before the data it stands for.
- **A recipe's `cpu.ordered = true`** has the compiler do every load and store of the app's code, each in its place. On an
  x86 host other threads then see them as on Windows. On an ARM host the processor may still move them. Metro Exodus
  (Visual Studio 2017, no list), told of 12 processors, read a render command before it was written in each of 5 runs, and
  in none of 6 with this. In `fixtures/bench` it costs 7 to 9 % of the sort and nothing that can be measured of the other four.

`tests/run.sh order` checks a list of our own.

## Waits

A signal satisfies the waits it can before its call returns, as on Windows. That holds for events, semaphores,
mutexes and threads' ends, for `WaitForSingleObject` and for `WaitForMultipleObjects`, on every base here:

- A thread that waits when `SetEvent` is called goes on, also when `ResetEvent` follows at once: one thread for an
  auto-reset event, every one for a manual-reset event. `PulseEvent` does the same in one call. An event nobody
  waits for stays set until a wait takes it or `ResetEvent` clears it.
- What a wait was given no other thread gets: an auto-reset event that released a thread is not set afterwards, and
  a semaphore released by two while four threads wait releases two and is left at 0.
- A wait for all of several objects takes none of them until it can take them all. Here it ends too when the last
  one is set and reset at once; on Windows Server 2025 it did so 1 or 2 times of 10, so no program can count on it.
- A wait whose time limit ends as the signal comes either has the signal or leaves it for the next wait.
- **Calls queued to a thread** (`QueueUserAPC`) are made in its next alertable wait, which ends (`WAIT_IO_COMPLETION`) before it looks at
  what it waits for: `SleepEx`, `WaitForSingleObjectEx`, `WaitForMultipleObjectsEx`, `SignalObjectAndWait`,
  `WSAWaitForMultipleEvents`, and `GetQueuedCompletionStatusEx`, which fails with that error. A plain wait leaves them. One queued
  before the thread starts is made first; to a thread that has ended, `ERROR_GEN_FAILURE`. On a virtual clock an alertable
  `SleepEx` with a time makes the calls that are there before and after it (`tests/run.sh apcs`, compared with Windows 11).
- A wait holds what it waits for: when another thread closes the handle meanwhile, the wait goes on. Only a completion
  port's last handle ends the waits on it.
- Of several threads that wait, the one that began first is taken first. Windows promises no order. A completion port is
  the exception ([below](#completion-ports)).

A waitable timer (`CreateWaitableTimerA`, `W`) is signalled by its time: at a date or a time from now, once or every
period. Periods that pass with no wait are not counted: it is signalled once. Setting it again clears its signal;
cancelling it does not. A completion routine is not called, and the log
says so. Its time is the host's, as a `Sleep`'s, also where `longest_frame` holds the clock; on a virtual clock it is
that clock's, and passes as a `Sleep`'s does ([sessions.md](../sessions.md)).

`fixtures/waits` checks it at 32 and 64 bits, on the host's clock and on a virtual one (`tests/run.sh waits`), and
prints the same on Windows (`.github/workflows/waits-windows.yml`).

## Completion ports

`windows-x86` and `windows-x64` have I/O completion ports (`CreateIoCompletionPort`, `PostQueuedCompletionStatus`,
`GetQueuedCompletionStatus` and `GetQueuedCompletionStatusEx`):

- **Files.** Reads and writes end before their call returns, and the packet of one that succeeds is in the port by
  then. In the `OVERLAPPED` the status is written last, after the bytes, and nothing of it is read or written after
  that: a thread that reads the status in a loop may free it as soon as the call has ended. The event is the one its
  handle named when the call began, though the handle is closed meanwhile and given to another event. A call that
  fails at once (a read at the end of the file, with an `OVERLAPPED`) posts none, nor does one whose event's handle
  has its low bit set. After `SetFileCompletionNotificationModes` with `FILE_SKIP_COMPLETION_PORT_ON_SUCCESS` a file
  posts none at all, since every call that succeeds has ended when it returns.
- **What can be given to a port:** a file or a named pipe opened with `FILE_FLAG_OVERLAPPED`, once, and a socket. Pipes
  and sockets post nothing: no one is at the other end. A 32-bit app gets no pipe: `CreateNamedPipeA` fails with
  `ERROR_NOT_SUPPORTED`.
- **Cancelling.** `CancelIoEx` finds nothing to cancel of a file (`ERROR_NOT_FOUND`): it has ended. A pipe's pending
  `ConnectNamedPipe` ends when its `OVERLAPPED` is named: its event is set, and `GetOverlappedResult` says
  `ERROR_OPERATION_ABORTED`.
- **Order.** Packets are taken in the order they came. Of several threads that wait, the one that began last is
  released first, as Windows documents it for ports. The number of threads that may run at once is taken and not kept.
- **Closing.** When the port's last handle is closed, the waits on it end with `ERROR_ABANDONED_WAIT_0`, also while a
  file given to it is open.
- The time-outs are those of the other [waits](#waits), also on a virtual clock.

`fixtures/ioport` checks it at 32 and 64 bits, on the host's clock and on a virtual one (`tests/run.sh ioport`), and
prints the same on Windows (`.github/workflows/ioport-windows.yml`).

## Thread-local slots

`windows-x86`, `windows-x64` and `xbox-series` give a program 1,088 slots with `TlsAlloc` and 4,079 with `FlsAlloc`, as
Windows does (the FLS ones since version 1903; slot 0 of those is given to nobody). One more is refused, and the log says
so once.

- A slot that is freed is 0 in every thread: what is allocated there next starts at 0, also in a thread that lived
  meanwhile.
- The first 64 TLS slots are in the thread's block (TEB) where programs read them: `gs:[0x1480 + 8 * slot]` in 64-bit
  code, `fs:[0xE10 + 4 * slot]` in 32-bit code. The others are in a block that a thread gets when it first sets one of
  them; `TlsExpansionSlots` (`gs:[0x1780]`, `fs:[0xF94]`) points at it.
- `FlsFree` calls the slot's callback on the thread that frees, with the value of each thread that lives and has one
  that is not 0.
- **Not as on Windows:** when a thread ends, the callbacks of its FLS slots are not called, and neither is a DLL's
  `DllMain` with `DLL_THREAD_DETACH`. There are no fibers.

`fixtures/slots` checks it at 32 and 64 bits (`tests/run.sh slots`).

## Work given to the thread pool

Work given to the thread pool runs on a thread of its own, started when the work is given: `SubmitThreadpoolWork`,
`TrySubmitThreadpoolCallback` and `QueueUserWorkItem` return at once, and the callback runs beside its giver. How soon
is the host's: in the page 4.1 to 6.7 ms after the call (Shadow of the Tomb Raider in Chrome on an M1, 32 pieces of
work). An app that looks at what the work makes without waiting for it runs a race, and here it loses it if it looks
within those milliseconds.

A recipe's `[quirks] pool_work_first = <ms>` gives such an app its order: work given to the pool runs first, if it is
done within `<ms>`.

- Each of the three calls returns when the callback of that piece of work has returned, or after `<ms>`, whichever comes
  first. After `<ms>` the callback goes on beside its giver, as without the quirk.
- A callback that needs what its giver does or holds after the call (an event it sets, a lock it has) cannot return in
  time: the call then takes its `<ms>`. So a value should be no longer than the app can stand at every such call.
- A callback may give work itself: its own call waits likewise, with a time of its own.
- The time is the host's, as a `Sleep`'s, also where `longest_frame` holds the clock. On a virtual clock (`SW_CLOCK`) it
  is that clock's: the call ends when the clock gets there, as a wait with a time-out does ([sessions.md](../sessions.md)).
- On a virtual clock a callback that does not wait takes no time while the frame thread gives the work or waits itself,
  unless it computes for more than a second of the host's time: then the clock moves to the call's limit, and the call
  returns ([sessions.md](../sessions.md), the one case decided by the host's time).
  When another thread gives it and the frame thread goes on presenting or sleeping, the clock moves meanwhile, and the
  `<ms>` can pass before the callback has begun.
- Not covered: `CreateThread`, and an app's own pool.

`fixtures/pool-first` looks right after each of the three calls, with the quirk and without, at 32 and 64 bits, on the
host's clock and on a virtual one (`tests/run.sh poolfirst`).

## The time between two frames

On the host's clock an app's time is the host's: a frame that took 300 ms took 300 ms, whoever was slow, the app or
the host (a pipeline being made, a page that is not shown, a slow disk). A recipe's `[quirks] longest_frame = <ms>`
holds the clock instead:

- From a presented frame on, the clock runs as the host's for `<ms>`, then stands until the next frame is
  presented. What the frame took beyond `<ms>` is time that did not pass. A frame is a present of any kind
  (DXGI's, Direct3D 9's, OpenGL's), by any thread; the thread that presented last is the **frame thread**.
- It is one clock: `QueryPerformanceCounter`, `GetTickCount`, `GetTickCount64`, `timeGetTime`,
  `GetSystemTimeAsFileTime` and what reads it (`GetSystemTime`, `GetLocalTime`, the C runtime's `time` and `clock`),
  and `rdtsc` move by the same time, on every thread, and never go back. The date is the host's when the clock is
  first read, and falls behind it by what did not pass.
- The sound is mixed up to this clock. While it stands nothing more is mixed: the host plays what it has (50 ms),
  then silence, and the sound goes on from where it was. So what an app times by its sound's position (a film's
  picture) stays in step with what it times by the clock. (The page then has the mixer mix a little faster, by 2 in
  1000 at most, until the 50 ms are there again: web/browser/audio-worklet.js.)
- Time the frame thread asks for passes: its `Sleep`, and a wait of its own that ends by its time-out or by a
  waitable timer, add their time to what may pass in that frame. An app that shows a picture and sleeps two seconds gets its two seconds.
- An app that waits for time by reading the clock: once the frame thread has read the standing clock 16,384 times
  in a frame, the time between its reads passes (a millisecond a read at most).
- Sleeps, time-outs and waitable timers are the host's, on every thread: a thread that sleeps 10 ms while the clock stands wakes
  10 ms later and reads that no time passed.
- Before the first frame, and from the frame thread's end until another thread presents, the clock is not held: it
  is the host's less what did not pass so far.

It is a quirk: without it nothing changes, and on a virtual clock (`SW_CLOCK`) it does nothing, a frame there being
its time already. Not held: a thread other than the frame thread that sleeps or waits while the clock stands is not
given its time (an app whose frame thread waits, with no time-out, for a thread that waits for the clock to move on
would wait for ever; none was met). A window's timers (`SetTimer`) are due by this clock.
`fixtures/longest-frame` reads four clocks around five long frames, with the quirk and without
(`tests/run.sh longestframe`).

BioShock Remastered counts no more than 67 ms of its own time for a frame, and its opening's camera follows the
real clock: after frames longer than that, 2.5 s in all, the player has not risen as far as the picture and drowns.
Its recipe says 50.

## A present and the display

A present may wait for the display's vertical blank, as the app asks:

- **Direct3D 9** (`base/windows-x86`): by the presentation interval of the device's `D3DPRESENT_PARAMETERS`, as it
  was made or last reset. `D3DPRESENT_INTERVAL_IMMEDIATE`: no wait. `D3DPRESENT_INTERVAL_ONE`, and `DEFAULT`, which
  is `ONE`: the next blank. `TWO`, `THREE`, `FOUR`: that many. A recipe's `[quirks] vsync = "forced"` makes it one
  whatever the app asked ([recipe.md](../recipe.md#quirks)).
- **DirectDraw** (`base/windows-x86`): `Flip` one blank, none with `DDFLIP_NOVSYNC`; `WaitForVerticalBlank` one. The two
  are counted apart, so an app that calls the one and then the other has a frame every blank, not every second.
- **DXGI**: by `Present`'s sync interval, 0 to 4. `WaitForVBlank` waits for one.
- **Vulkan** (64-bit): one blank in `FIFO` and `FIFO_RELAXED`, none in `IMMEDIATE` and `MAILBOX`.

The blanks are those of a display at `run.display`'s refresh (60 Hz when the recipe names none; DXGI's and Vulkan's are
always 60 Hz in a browser, and the real display's in the native host's window). A present goes by the host's own
refreshes where it counts them (`GPU_H_REFRESHES`, [host.md](../host.md)), and else, as in a page that is not seen, by the host's clock, from the first present that waits.

Direct3D 9, DirectDraw and `WaitForVBlank` do so on two more conditions, as a game that moves a step a frame must keep
its speed: `run.display`'s refresh is 60 Hz, and the count grows by 57 to 61 a second, measured over 2 s or more (the first 2 s
are taken to be right, and a rate that changes later is noticed when the measurement ends, up to 2 s after). So on a display of 60 or 120 Hz a frame stays for one or two refreshes, and the game runs at 60
frames a second on both. At 50, 75, 144 or 240 Hz, and where the browser gives a page 30 frames a second, it is the
clock's 60 a second: some frames there stay a refresh longer than others.
Where the count is 57 to 59 (a display of 65 Hz, a page that misses some refreshes) such a game runs up to 5 % slower than by the clock.

A frame that comes later than its blank is shown at once, and the blanks are counted again from it: an app slower than the display does not wait a period more
after every frame, as it would on a display, and one that holds itself to fewer frames a second than the display
never waits. Nothing waits on a virtual clock (`SW_CLOCK`), where a frame is its time already, nor with
`SW_PACE=off` (the page's `pace=off`).

`fixtures/d3d9`'s `interval.c` resets a device for each of Direct3D 9's intervals and counts the blanks a frame
took, with the quirk and without, and on displays of 30 to 144 Hz that count their refreshes (`tests/run.sh vsync9`).

## DirectDraw and Direct3D 6

The `ddraw` library of `base/windows-x86` is DirectDraw's interfaces 1 and 4 and Direct3D 6's (`IDirect3D3`,
`IDirect3DDevice3`), on the runtime's Direct3D 9. A recipe that does not name it gets a DirectDraw object that answers
only what a program asks about the graphics card.

- **A surface's bytes are the app's to write.** What it changed between `Lock` and `Unlock` is sent to the GPU, pixel by
  pixel, so what Direct3D drew beside it stays. A `Lock` of a surface Direct3D has drawn into since waits for the GPU
  and reads it back.
- **What is written on the front surface is shown** when the app next looks at its message queue, or after 50 ms of
  writing without doing so. A program that draws its menus there never calls `Flip`.
- **`Blt` and `BltFast`** run on the CPU, with colour keys, between surfaces of one format.
- **256 colours**: a surface with no palette of its own has the primary's, and a new palette there recolours its back
  buffers and what is shown.
- **Modes**: five are listed, 640x480 to 1600x1200, each in 8, 16 and 32 bits; one of any size up to 4096x4096 can be
  set. Direct3D draws in 32 bits whatever the mode is; a 16-bit surface is read back in 16.
- **Video memory**: 240 MiB free at the start, less what the surfaces take. An app may make a texture to see what it
  takes.
- **A gamma ramp** is kept and given back. The picture is not changed by it.
- **Not there**: `GetDC` of a surface, overlays, execute buffers, vertex buffers, and the interfaces 2 and 7. A call
  of one is logged, and stops the app in strict mode.

`fixtures/ddraw` prints the same lines as under Wine (`tests/run.sh ddraw`).

## The window of a 64-bit app

What `base/windows-x64` answers of user32, gdi32 and the DLLs beside them, besides the window itself:

- **What GDI draws is shown nowhere.** The window shows the frames of Direct3D, Vulkan and OpenGL. Drawing on the screen or in a
  window succeeds. A bitmap has pixels: `FillRect`, `Rectangle`, `LineTo` and `BitBlt` between bitmaps are done, and a
  DIB section's are the app's to read. Regions are real.
- **There is no font.** `TextOutW`, `DrawTextW` and `GetTextExtentPoint32W` fail, and the log says so once.
- **No menus, dialogs, touch screen, input method or window timers** (`SetTimer`): what makes one fails with Windows' error for it.
- **OpenGL is a library** (`libraries = ["opengl32"]`). Without it `LoadLibrary("opengl32.dll")` finds nothing and there is no pixel
  format to choose. With it there are two (32 bits of colour, 24 of depth, with 8 of stencil and without), double-buffered, and
  OpenGL 2.1 as a program with GLSL shaders uses it: programs of one vertex and one fragment shader in GLSL 1.10 or 1.20, vertices from
  memory or buffer objects, 2D textures of 8-bit formats with mipmaps, framebuffer objects with a texture's first level and a depth
  buffer. The one extension it names is `GL_ARB_framebuffer_object`. A window's picture is the window's, whichever context draws there. The first use of something here that is not
  done is said in the log, and stops a strict run; a function that is not there at all has no address (`wglGetProcAddress` gives 0; `SW_GL_STATS` logs each):
  - **OpenGL's**: a draw without a program (the fixed-function pipeline), the stencil test, `glBlitFramebuffer`, renderbuffers with
    samples, textures that are not 2D or whose first level is not 0, `GL_CLAMP_TO_BORDER` (`GL_CLAMP` repeats the edge), buffers that pixels are read from
    or written to. Not there: copies from the screen into a texture, `glGetTexImage`, a constant blend colour, `glDrawBuffers`, `glUniform2i` to `4i`, compressed textures, `glPolygonMode`, and
    much of what only asks for state. A framebuffer whose texture is of a luminance or an alpha format is
    not supported (`GL_FRAMEBUFFER_UNSUPPORTED`). Lines and points are a pixel wide, whatever is asked: the only width `glGet` names.
  - **One draw** brings at most 256 MiB of vertices (16 bytes for each attribute of each) and as much of indices. A larger one is left out, with `GL_OUT_OF_MEMORY`.
  - **GLSL's**: functions other than `main`, arrays, structures, `ivec` and `bvec` types, samplers but `sampler2D`, `do` loops, `++`, `--` and `=` within
    an expression, a uniform's own value, `texture2D` in a vertex shader, the fixed-function pipeline's variables, `gl_FragCoord`,
    `gl_FragData`, derivatives, macros with arguments; of GLSL's own functions `texture2DProj` and the `Lod` forms, `refract`, `faceforward`,
    `matrixCompMult`, `outerProduct`, `transpose`, the comparisons of vectors (`lessThan` and its kin, `equal`, `any`, `all`, `not`), `noise1` to `noise4`, `ftransform`. Such a shader does not compile: its log has the line and the reason.
  - Contexts share no objects (`wglShareLists` fails).
- A window has a DC of its own, the same at every `GetDC` until `DestroyWindow`; the screen's is another. A window past the 64th that asks while 64 have one gets the screen's.
- A hook (`SetWindowsHookExW`) is accepted and never called; the log says so.
- **A program makes no input** (in a 32-bit app too): `SendInput` inserts none and fails with `ERROR_ACCESS_DENIED`; the log
  says so once. There is no caret: `SetCaretPos` fails the same way.
- The clipboard is the app's own: no other program reads or fills it.
- `ShellExecute` starts nothing and opens no page (`SE_ERR_FNF`). The log says what was asked for, up to a `?`.
- The window manager composes (`DwmIsCompositionEnabled`), at 60 Hz: `DwmFlush` waits for the next refresh, on a virtual
  clock too.

## Whose messages a thread gets

`GetMessage` and `PeekMessage` give a thread what is its own: the messages of the windows it made, those posted to it
(`PostThreadMessage`, winmm's `CALLBACK_THREAD`), its windows' `WM_PAINT`, its timers and its `WM_QUIT`. In a 32-bit app
each thread has a queue of 256 messages, made when it makes a window, looks for a message or posts itself one.
`PostThreadMessage` to a thread without one fails with `ERROR_INVALID_THREAD_ID`, as on Windows. A window's procedure
runs on the thread that sends the message, not on the window's own; what it posts with `PostQuitMessage` is still for
the window's thread. In a 64-bit app the threads' messages are kept in one row of 256, each with its thread, and
`PostThreadMessage` takes any thread that is there. A window's `WM_PAINT` comes when no posted message is
left, after a `RedrawWindow` with `RDW_INTERNALPAINT` (once, however often it was asked for before that). A window made
with a parameter gets `WM_NCCREATE` and `WM_CREATE`; one made without gets no message at its creation.

## The pointer

A program that sets a cursor (`SetCursor`) has it over its window while `ShowCursor`'s count is 0 or more, as on Windows.
A browser hides its own pointer while a page has the mouse, so the page draws one: an arrow, whatever the cursor's shape, at
the program's cursor. The runtime says where it is in the input ring ([host.md](../host.md), `win32_input_open`, word 3).

- It is drawn in `base/windows-x64` and `base/windows-x86`.
- A window class's cursor is not looked at: a program that calls `SetCursor` nowhere has no pointer, and one that hides its
  cursor and leaves it to `DefWindowProc` to bring the class's back has none either.
- In `base/windows-x86` a window is sent `WM_SETCURSOR` before each message of the mouse's that its thread reads, unless the mouse
  is captured: a program can set or hide its cursor there. In `base/windows-x64` it is not sent.
- `SetCursor` gives the cursor before. Cursors have no picture: `LoadCursor`'s handle is a number.
- `CreateCursor` gives each its own handle. One made blank (every AND bit 1, every XOR bit 0), as a program makes to hide
  the pointer, has no arrow drawn for it. `DestroyCursor` leaves the pointer as it is until the next `SetCursor`.
- In `base/windows-x86` a cursor that `CreateIconIndirect` makes blank (the mask all ones, the colours all zero), as SDL 2
  does to hide the pointer, is one of those too. In `base/windows-x64` it is not told from another, nor is a blank one from a
  resource, a file or `CreateIconFromResource` in either.
- `SetCursor` of a cursor of `CreateCursor`'s, or of such a blank one, that was destroyed fails (`ERROR_INVALID_CURSOR_HANDLE`),
  and the one that is set stays.
- `ClipCursor`'s rectangle holds the cursor, until the display's mode changes; with none the screen does.
- Direct3D 9's own cursor (the device's `SetCursorProperties`, `SetCursorPosition` and `ShowCursor`) is not drawn.
- None is drawn while a DirectInput mouse is held exclusively, or where the cursor is outside the window in front.

## DLLs and controllers

`GetProcAddress` takes a function's number as well as its name, for the DLLs the base answers for whose numbers it
knows. `xaudio2_9redist.dll` has `XAudio2Create` by the number 1 too. In `base/windows-x64`, `xinput1_4.dll` has XInput's functions by name and by number (2 is `XInputGetState`, 3
`XInputSetState`); it and `xinput9_1_0.dll` both answer for the host's first gamepad, and `LoadLibrary` finds both. In
`base/windows-x86`, `xinput1_3.dll` answers for it too, by name and by number (2 `XInputGetState`, 3 `XInputSetState`,
4 `XInputGetCapabilities`, 5 `XInputEnable`, 6 `XInputGetDSoundAudioDeviceGuids`, 7 `XInputGetBatteryInformation`,
8 `XInputGetKeystroke`, which has none to give). Every other controller is not connected.

In `base/windows-x86`, a window that asked for notices of every class of device, or of HID's or
XInput's (`RegisterDeviceNotificationW`), is sent `WM_DEVICECHANGE` when the host's first gamepad comes
(`DBT_DEVICEARRIVAL`) or goes (`DBT_DEVICEREMOVECOMPLETE`), the next time its program looks for messages; the notice names
no device. When the message queue is full, the notice waits until there is room; a change that is over by then is not told.

`hid.dll` and `setupapi.dll` are in both bases: there are no HID devices, and every list of devices is empty.

In `base/windows-x86`, `xinput9_1_0.dll` answers for the first gamepad as `xinput1_3.dll` does, for a program that imports it:
`XInputGetState`, `XInputSetState`, `XInputGetCapabilities`, `XInputGetDSoundAudioDeviceGuids`. DirectInput lists the mouse and
the keyboard, and no controller.

XAudio2 2.7 is a COM class and no DLL an app imports: in `base/windows-x86`, `CoCreateInstance` makes it when the recipe
names the library `xaudio2`, and otherwise says the class is not registered. It plays PCM, 32-bit float and Microsoft's ADPCM,
through submix voices and output matrices, and calls the engine's and the voices' callbacks. ADPCM's buffers are one stream of
bytes: a block cut by a buffer's end goes on in the next buffer, and `FlushSourceBuffers` begins a new stream. It has no effects and no filters
(each is said once; `SW_STRICT=1` stops), and refuses xWMA and XMA.

## Local time

An app's local time is that of the computer it runs on. A host says the zone in `SW_TZ`, as the TZ rule of POSIX:
`STD-9` is nine hours east of UTC all year, `STD-1DST-2,M3.5.0/2,M10.5.0/3` one hour east, with a summer time from the
last Sunday of March, 2:00, to that of October, 3:00. Names in the rule are not read.

- **It tells the app something about the person who plays**: roughly where they are, as Windows does. The browser
  and Node make the rule from the offsets JavaScript gives, and it names no place. A host may leave `SW_TZ` out, or
  give it empty; then local time is UTC. A rule that cannot be read is said once, and is UTC too.
- On a virtual clock (`SW_CLOCK`) a host gives none, so a run is the same on every computer.
- `FileTimeToLocalFileTime` and `LocalFileTimeToFileTime` use the offset of now for every date, as Windows documents
  them. `SystemTimeToTzSpecificLocalTime` and the C runtime (`_localtime64`, `_mktime64`, `strftime`) use the offset of
  the date itself.
- Limits: the rule is this year's, and holds for every year; a zone with more or fewer than two changes this year has
  the offset of now all year. `GetTimeZoneInformation`, `GetDynamicTimeZoneInformation` and the C runtime's `__tzname`
  leave the zone's names empty, but for UTC's. `_strdate` and `_strtime` tell
  UTC in a 32-bit app.

`fixtures/zone` checks a northern and a southern zone, one without summer time, none, and a rule that cannot be read
(`tests/run.sh ucrt`).

## Regions

`VirtualAlloc` gives a region at a multiple of 64 KiB, and refuses as Windows does (`fixtures/regions`, at 32 and 64 bits:
`tests/run.sh regions`):

| Call | Error |
|---|---|
| `MEM_RESERVE` at a place of which any part is in a region, with `MEM_COMMIT` or without | 487 (`ERROR_INVALID_ADDRESS`) |
| `VirtualFree` with `MEM_RELEASE` and a size that is not 0 | 87 (`ERROR_INVALID_PARAMETER`) |
| ... with `MEM_RELEASE` and an address outside a region's first page | 487 |
| ... with `MEM_DECOMMIT` where no region is, or with size 0 and an address outside a region's first page | 487 |
| ... with `MEM_DECOMMIT` past the region's end | 87 |

What is refused changes nothing. Two answers are not Windows': an address that is in no region is a wish, and the region is
given at another place (Windows gives that place or refuses, and refuses `MEM_COMMIT` alone there); and `MEM_RELEASE` and
`MEM_DECOMMIT` in one call release (Windows refuses, 87). The console's graphics memory (`xbox-series`) is no region: a
block is released by its start, whatever the size says, and `VirtualFree` with an address inside one answers `TRUE` and
does nothing.

## Code that writes over itself

Lifted code does not follow what an app writes over its own instructions, with one exception. In a 32-bit app, a store
to a fixed address that lies inside a lifted instruction marks that instruction's displacement or immediate: it is then
read from memory each time the instruction runs. Thief Gold's software texture mappers set their strides and shifts
this way. The lifter says how many fields there are (`self-modifying code: ...`), and how many instructions have their
first byte written, which is not followed. A field it does not read is named in a line of its own: the target of a jump
or a call, the count of an MMX or SSE shift, the immediate of a shuffle, and a few more. A store through a register is
not seen, and of a store that reaches into the next instruction only the first field is.

## The address space of a 32-bit app

`base/windows-x86` gives an app the regions it asks for (`VirtualAlloc`) below 2 GiB. An exe whose header is marked
`IMAGE_FILE_LARGE_ADDRESS_AWARE` is given them up to 4 GiB, as on 64-bit Windows. The exe's flag decides, not a
DLL's.

## Direct3D 9

`base/windows-x86`'s, as the library `d3d9`. An app sees one adapter with vertex and pixel shaders to model 3.0.

- **Shader model 3.0**: the vertex and the pixel shader meet by the semantics they declare: `COLOR0` and `COLOR1`, `FOG0`,
  `TEXCOORD0` to `TEXCOORD9`, `NORMAL0`, `TANGENT0`, `BINORMAL0`. `vPos`, `vFace`, `texldl` and pixel constants to
  `c223` work. The fixed fog is not put after a pixel shader of this model.
- **Refused, with the reason in the log** (`SW_STRICT=1` stops): a texture read in a vertex shader, inputs and outputs
  indexed by `aL`, a pixel shader that reads another semantic or one its vertex shader does not write.
- **A sampler with no texture** reads black, opaque, whatever kind the shader declares.
- **A depth buffer smaller than the target**: what is drawn with the two is drawn without depth, and the log says so once.
  A clear of that buffer asked meanwhile is done when it is next drawn with. Windows' answer was not measured.
- **The display's modes** (`EnumDisplaySettingsA`): those of a list of 32-bit modes that fit `run.display`, and its own
  size when the list has it not. A recipe with no `display` has the whole list, to 1600x1200.

`fixtures/d3d9/pixels.c` draws model 3's rules a square each (`tests/run.sh d3d9pixels`); `tests/run.sh sm` has the
translator's refusals.

## OpenGL

The library `opengl32` of `base/windows-x86` draws with the page's WebGPU. What an app is told, and what is there:

| | without a quirk | `[quirks] opengl = "2.1"` |
|---|---|---|
| `GL_VERSION`, `GL_SHADING_LANGUAGE_VERSION` | `1.1.0`, none (`GL_INVALID_ENUM`) | `2.1.0`, `1.20` |
| `GL_EXTENSIONS` | the extensions id Tech 3 and id Tech 4 draw with | those, `GL_EXT_framebuffer_object`, `GL_EXT_blend_func_separate`, `GL_EXT_blend_minmax`, `GL_EXT_blend_subtract`, `GL_EXT_draw_range_elements` |
| `wglGetProcAddress` | every function of OpenGL 1.1 to 2.1 and of these extensions | the same |

- **GLSL** 1.10 and 1.20: a vertex and a fragment shader. A shader with a mistake, or with what is not done, does not
  compile, and `glGetShaderInfoLog` says the line. Of the fixed function's variables a vertex shader has its inputs
  (`gl_Vertex`, `gl_Normal`, `gl_Color`, `gl_MultiTexCoord0` to `7`); the matrices and `gl_TexCoord` are not there. A
  sampler is read by the fragment shader only; 8 textures, 16 attributes, 15 rows of varyings, 1,022 rows of uniforms, and at most 64
  names of each of these kinds. A `?:` with a function that has an effect is not there: both sides would be computed.
  What a browser would refuse does not compile either: more than 40 blocks (a loop is up to 3) or 64 parentheses inside
  each other, 250 terms or 120 `else if`s in a row. `gl_PointSize` can be written and does nothing: a point is a pixel.
  What else is not translated is listed in `rt/windows-x86/gl_glsl.h`.
- **A framebuffer object** has one colour buffer (a level of a 2D texture, or a renderbuffer) and one depth and stencil
  buffer (a renderbuffer or a depth texture, whatever its format: 24 and 8 bits). `glCheckFramebufferStatusEXT` answers
  `GL_FRAMEBUFFER_UNSUPPORTED_EXT` for a cube map's face, a 3D texture, a second colour buffer, and a depth buffer
  alone; a draw into one that is not complete is left out, with `GL_INVALID_FRAMEBUFFER_OPERATION_EXT`.
  With only a depth or only a stencil buffer attached, the test of the other passes.
- **Pixel buffers**: a texture's pixels come from a buffer object bound to `GL_PIXEL_UNPACK_BUFFER`, and what is read
  goes into one bound to `GL_PIXEL_PACK_BUFFER` (`glReadPixels`, `glGetTexImage`), at once. One that is mapped, or whose
  end is passed, is `GL_INVALID_OPERATION`.
- **A depth texture** is only drawn into. It has one level and starts without pixels; a draw that reads one is said in
  the log: a shader reads black, and the fixed function draws as if the unit had no texture.
- **Texture levels** are made by `glGenerateMipmapEXT`, and by `GL_GENERATE_MIPMAP` each time level 0 is given or changed
  (not of a cube map). Every level is made anew then, which is slow for an app that changes a large texture often.
- **`glBegin`** with a GLSL program: each vertex has its position, colour and the coordinates of units 0 and 1. What else
  the program reads (`gl_Normal`, other units, its own attributes) is what it was at the first vertex, for every
  vertex; one that changed since is said in the log.
- An occlusion query's counter has 0 bits (`GL_QUERY_COUNTER_BITS_ARB`), OpenGL's way to say there is none.
- **Not done** (each said once in the log; `SW_STRICT` stops there): 3D textures, sRGB textures, fog coordinates and secondary colours from arrays,
  `glStencilFuncSeparate` and its kin, the attribute forms no app here has used (`glVertexAttrib4sv`...), and what `rt/windows-x86/opengl32.c`'s header lists.

## Direct3D 11 and DXGI

`base/windows-x64` answers for `d3d11.dll` and `dxgi.dll` itself. `base/windows-x86` has them as the library
`d3d11`: a recipe of a 32-bit Direct3D 11 app names it (`libraries = ["d3d11"]`), and an app that loads `d3d11.dll`
or `dxgi.dll` by name finds it then. Both give the same Direct3D 11:

- One adapter, a hardware one. `D3D11CreateDevice` takes the first of the app's feature levels from 9_1 to 11_1
  (11_0 when it names none).
- The device is an `IDXGIDevice`; its adapter's parent is the factory (`IDXGIFactory` to `IDXGIFactory2`), and
  `CreateSwapChain` and `CreateSwapChainForHwnd` take the device. A swap chain of size 0 takes its window's client
  area, at creation and in `ResizeBuffers`.
- Shaders are DXBC (shader models 4 and 5). An image may carry their translation ([recipe.md](../recipe.md#shaders));
  a host translates the others when the app makes them.
- `SetPrivateData`, `SetPrivateDataInterface` and `GetPrivateData` keep an object's data until it is released; an interface kept
  so has a reference for as long.
- A blend, depth, rasterizer or sampler state made again while one of the same description is there is that object, with a
  reference more.
- Deferred contexts are refused: `CreateDeferredContext` fails with `E_NOTIMPL` and gives no context.

Direct3D 12 is `base/windows-x64`'s only: on `base/windows-x86` a swap chain is made for a Direct3D 11 device. What its
objects say is as on Windows 11 (`fixtures/d3d12/objects.c`):

- **A resource's description** (`GetDesc`) has the levels and the alignment it got: a texture made with 0 levels says how
  many it has, and alignment 0 is 65536 (4 MiB with several samples, which take one level).
- **`GetCopyableFootprints`**: a compressed format's levels are whole blocks of 4x4, the smallest too. Offsets are aligned
  to 512 from the base offset, and the total ends with the last row's bytes.
- **Private data** is kept as Direct3D 11's is, on the device and on every object it makes.
- **Root signatures** are serialized in versions 1.0, 1.1 and 1.2. The flags of 1.1 and 1.2 are kept in the blob and change nothing.
- **The adapter** is "pisco WebGPU", and its vendor and device id are 0x5357: Metro Exodus takes no adapter whose device id is 0.
- `SetResidencyPriority` succeeds and does nothing.

The display differs, as the bases' windows do:

| | `base/windows-x86` | `base/windows-x64` |
|---|---|---|
| `IDXGIAdapter::EnumOutputs` | one output, `\\.\DISPLAY1`, whose desktop is the screen's mode: 1024x768 until the app changes it | one output, `\\.\DISPLAY1`, whose desktop is the screen user32 tells of (1920x1080); its `HMONITOR` is the one `MonitorFromWindow` and `GetMonitorInfo` take |
| `GetDisplayModeList`, `FindClosestMatchingMode` | at 60 Hz, for the formats a display shows: of 16 sizes from 640x480 to 1920x1200, those that fit `run.display`, and `run.display`'s own size last when it is none of them; all 16 when the recipe names no display. With `SW_DISPLAY` (the native host's window) that display stands for the recipe's. An app that takes the largest mode it is offered draws at the recipe's size | |
| `SetFullscreenState` | the window fills the screen at the swap chain's size, and goes back to its place | the window is the whole display already: `GetFullscreenState` says what was asked for (Direct3D 11), and nothing moves; a Direct3D 12 swap chain's state stays windowed |
| `ResizeTarget` | the window's client area takes the size (`WM_SIZE`) | the same |

