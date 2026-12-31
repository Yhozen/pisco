# Debug runs: how an app ran, recorded

For development. A debug run is a folder of files that say how an app ran: each frame's time, the host's own counters, what the app
printed, how it ended. One thing makes it, one thing sends it, and every place that takes it has the same addresses:

- **The recorder** is in the [native host](native-host.md): `SW_DEBUG_RUN=<folder>` has it write the run down. It writes files and opens no
  connection. [A page](#a-game-in-a-page) has the same recorder, and sends its files to the server it came from.
- **The launcher**, `tools/debug.mjs`, starts an app with the recorder, keeps what only a program outside the app can know, and sends
  the run's files as they come.
- **The places** are the [debug Worker](../cloud/README.md#debug-runs) and a developer's own computer, while the **collector** runs
  on it.

PISCO Play and `pisco` never set the variable, never start the launcher, and send nothing. A page has the recorder's files
beside it and loads them only when its own address says `SW_DEBUG_RUN`: whoever writes that in the address of a published
page makes it send the run's first file to the site it came from, which takes no runs and refuses it, and nothing more is sent.

```sh
node tools/debug.mjs run --tag benchmark=forest --tag rays=0 <image> [arguments]   # a run, sent to the places of ~/.pisco/debug.json
node tools/debug.mjs collect                                                       # this computer takes runs, in out/debug-collected
node tools/debug-run.mjs out/debug-collected/<run> <another>                       # their frames, a run beside the other
node tools/debug-run.mjs --from 12 --to 24 <run>                                   # a part of it, in seconds since it began
node tools/debug-run.mjs --to-mark report --last 12 <run>                          # the 12 s before a moment the launcher marked
node tools/debug.mjs kit --for win32-x64 --to https://<this computer> a.steps.json # a test for another computer, as one archive
```

Of a part, `--from` or `--from-mark` says where it begins and `--to` or `--to-mark` where it ends; `--last <s>` is the seconds before
its end. A part without frames says so. `(cut short)` after a run: its recorder did not end, and up to its last 10 s are not there.

**Tags** tell a run from another: `<name>=<value>`. A name is small letters, digits and `-`, 32 at most; a value is up to 64
characters without a comma. They are what the person says of the run. What the host found is beside them: whether the GPU has ray
queries (`gpu.json`), and whether structures for rays were built at all (`total.rays` of a sample). A run tagged `rays=1` in which
none was built traced nothing.

## Levels

How much a run records. A level is asked for by its name, and each has what the one before it has.

| Level | Records | Where |
|---|---|---|
| `run`, the default | each frame's time, the long frames with what they waited for, the counters, what was printed with its times, the marks, how it ended, the power | the native host, and a page |
| `gpu` | how busy the GPU and the host's threads were | the native host |
| `trace` | for some seconds, what each thread did, as a file Perfetto opens | [not there yet](#not-there-yet) |
| `capture` | a frame's GPU commands | not there yet |

`gpu` is `--level gpu` of the launcher, `"level": "gpu"` of a step, or `SW_GPU_LOAD=1` beside `SW_DEBUG_RUN`: the
[native host's meter](native-host.md), whose totals are kept in every sample. A level adds what it needs and takes nothing away:
`SW_GPU_LOAD=2` in the environment (or in a step's `"env"`, which wins) stays 2, anything less than 1 becomes 1, and a run of
level `run` with the variable set has the load too. The reader has a line for it (Horizon's forest on an M1):

```
  load   37.5 to 55.8 s, 7472 frames, ms a frame: the GPU says no times; this thread 1.15; the add-on's: destroy 0.64, encode 1.21, gpu 0.42, line 0.97, make 0.05, submit 0.15, waited 0.14, writes 0.01
```

`this thread` is Node's, which reads the app's commands. The add-on's are its GPU thread (`gpu`, of which `groups` and `make`),
the threads that encode (`encode`), and the line that submits (`line`, of which `submit`, `writes`, `destroy` and `waited`:
how long it waited for the encoders to finish the lists it was about to submit. How long it had nothing to do is not measured).

The line is of the samples that hold the frames of the part asked for, each sample whole: the same part as the frames' line
above it, by the same end. A sample says what its ten seconds took, and the first what was done since the app opened its GPU,
which is where its `from` is: the app's loading before that is in no sample. So the first sample has the work before the
first frame in its "a frame", and a part later in the run does not. Of a part in which the app drew nothing, no load is said.
When a sample between two is lost, the one after it is left out (its totals would count the lost one's time as its own), and
the line says of how many seconds it is: `30.0 to 70.0 s (20.0 s of it: a sample is lost)`.

Where the GPU gives times between a submission's commands, the line has the GPU's own time by its timestamps, at each
submission's begin and its end, as `the GPU 16.01 (96 % of the time) in 2.0 submissions` (a line of the test's: **no run on such
a GPU was made yet**). When the app draws as fast as it can, near 100 % of the time means the GPU is what a frame waits for,
and far below means the threads are; an app that is paced (`SW_PACE`, a window's refresh) is far below either way. With
`SW_GPU_LOAD=2` the last sample of a run that ended by itself then has the pipelines the GPU spent most of its time on, by
their shaders' names, and the reader says the first six; of a run ended from outside it says they are not kept. A pipeline's
number is given again when the app lets one go, and its time is then under the later one's name.

**An Apple GPU gives no such times** through Metal (this M1 lists `timestamp-query` alone: times where a pass begins and
ends), so its run has the threads and `the GPU says no times`. The meter needs wgpu's `timestamp-query-inside-encoders`, and
`-inside-passes` for the pipelines; wgpu has both for Vulkan and Direct3D 12, which is not checked here. What the meter costs
where the GPU gives times (two more lists and a read-back for each submission) is not measured either.

## The launcher

```sh
node tools/debug.mjs run [options] <image> [the app's arguments]     # or: <app.wasm> <exe> [arguments]
node tools/debug.mjs run --outside [options] <program> [arguments]   # a program of this computer: the real game, to compare with
node tools/debug.mjs send [<run's folder>...]                        # runs made by hand, or not sent yet
```

It makes the run's folder (`debug-runs/<run>` in PISCO's home folder, or below `--runs`), starts the app on the native host with the
recorder, and stays until the app has ended and the run is sent. The app's own settings are the environment's, as for
`web/run-node.mjs`: `SW_WINDOW=full`, `SW_ENVIRON`, `SW_SAVES`. The options come before the app; what follows it is the app's.

| Option | Does |
|---|---|
| `--tag <name>=<value>` | a tag; more than once |
| `--note <text>` | kept with the run's end |
| `--mark <name>=<pattern>` | each line the app prints that the pattern (a regular expression) finds is a moment of that name. `tools/debug-run.mjs --from-mark <name> --to-mark <name>` then reads the frames between two: a benchmark's flight, without the loading before it |
| `--add <name>=<path>` | after the app ended, the file at the path is kept in the run as `files/<name>`: the app's own report, a picture. Of a folder, the newest file this run wrote there: an older one is not this run's, and a link in the folder is not followed. 8 MiB at most |
| `--most <seconds>` | the app is ended when it takes longer, and the run's end says so |
| `--level run` or `gpu` | [how much is recorded](#levels). Not `gpu` with `--outside`: a program of this computer is not measured from the inside |
| `--from-mark <name>`, `--to-mark <name>`, `--last <seconds>` | the part of the run its figures are read of, kept with it: between two of its marks, or the seconds before one (`--to-mark report --last 12`: a benchmark's flight, which ends where the app prints its report). Whoever reads the run reads that part, unless told another |
| `--to <url>`, `--key <file>` | a place, and the file with its key if it asks for one; more than once. Without `--to`: `--places <file>`, else `debug.json` in PISCO's home folder |
| `--runs <folder>` | where runs are kept |

**Why a program of its own sends.** A driver that crashes takes the app's process with it. The launcher is still there: it has the
last lines the app printed, how it ended, and sends what the recorder had written. A key is read by the launcher and never enters the
app's process or its environment.

**A program of this computer** (`--outside`) is not recorded, since no host of pisco's runs it: its run has what it printed, its
marks, its end and the files added. The frames of the real game are in its own report, which `--add` keeps. Its arguments are kept as
they were given: a line that holds a password or a token is no line for a debug run.

**How it ends.** `run` ends with the app's own code: 1 when a signal ended the app, 127 when it did not start, 2 when the line was
wrong and nothing was started. A run that could not be sent does not change the code. `send` ends with 0 when nothing is left to
send, with 1 when a file was refused or is left.

A signal is the app's, and the launcher stays to write the run's end. At a terminal a Ctrl-C, and the terminal's closing, reach the
app on their own: the launcher does not give the app a second one, which an app takes for "now, without saving". Started by another
program (no terminal), the launcher passes on a SIGINT or a SIGHUP it gets. A SIGTERM is always passed on.

The run's end is the app's own. A program the app left behind (a wrapper that starts the game and ends, a helper) may still have
the app's output open: what it prints in the next two seconds is in the run's log, then the run is written and sent without it.
The launcher itself stays until that program ends or a Ctrl-C, and still shows what it prints: a program whose output nobody reads
is ended by the system when it prints.

A run that could not be sent stays in its folder, and goes with the next run or with `send`: to the places it was started for
(`sent/places.txt` beside it), and to no other. A run started for a developer's computer is not sent to the Worker because a later
run is. `send <folder>` is the way to send a run somewhere else: it sends that run to every place named now. A run made by hand
(`SW_GPU=native SW_DEBUG_RUN=<folder> SW_DEBUG_TAGS=rays=1 node web/run-node.mjs ...`) is sent by `send <folder>` too, under a name
made from when it began.

## The places

A place takes one file of one run at `PUT /runs/<run>/samples/<number>.json.gz` or `PUT /runs/<run>/files/<name>`, and answers as
the [Worker's page](../cloud/README.md#debug-runs) says: kept, there already, later, or refused. `<run>` is when the run began, UTC,
and some chance: `20261230-141502-a1b2c3`. A sample is 256 KiB at most, a file 8 MiB. A file that is there is never replaced.

```json
{ "to": [{ "url": "https://pisco-debug.rccpr.tech", "key": "debug-key" }] }
```

That is `debug.json` on the developer's computer: the places, each with the file its key is in (beside `debug.json`, or a whole
path; never the key itself). A test computer names the developer's computer and has no key:
`{ "to": [{ "url": "https://<your computer>.<tailnet>.ts.net:8460" }] }`, or `--to` with that address. A key goes over https, or to
this computer itself, and nowhere else.

The sender asks each place for each file once it is whole, `start.json` first and `end.json` last, and writes down what the place
answered beside the run (`sent/`). What a place puts off is asked again: after the time the place says (a minute at most at a time),
else later each time. What it refuses is said and not asked again; a file larger than a place takes is never sent. A place that
sends elsewhere (a redirect, a network that wants a sign-in first) is asked again later, and nothing goes where it points. The
launcher stays for a place that still takes files, for two minutes after the app's end or after the last file the place took; then
it leaves, and what is left goes the next time. A place that gives no answer at all (nothing listens there, or it takes a request
and says nothing) has ten seconds, from the launcher after the app's end and from `send`. Both wait out a place that counts the
files of a minute.

Two answers are of the place and not of a file: 401 (it does not know the key) and 421 (a collector that does not take the name it
was asked by as its own). Nothing is written down for them, so all of the run goes once the key or the name is right.

`send` without a folder sends each run of `--runs` to the places it was started for. A run that was started for no place (one made
with `SW_DEBUG_RUN` alone, one a collector keeps) is counted and not sent: `send <its folder>` sends it to every place.

**The collector** makes a developer's computer a place:

```sh
node tools/debug.mjs collect [--port 8460] [--runs out/debug-collected]
tailscale serve --bg --https=8460 http://127.0.0.1:8460    # for the other computers of your tailnet
```

It listens on this computer alone, asks for no key and counts no rate: who else reaches it is the tailnet's to say, and whoever
reaches it can add runs. It keeps a run as its sender has it, `<run>/files/` and `<run>/samples/`, which `tools/debug-run.mjs` reads,
and when a run's `end.json` comes it prints what the run says. With less than 1 GiB free it keeps nothing more, and says later.

With places of its own (`--to`, `--places` or `debug.json`) it passes what comes on to them, a run after the other: the test
computers then need no key, and the developer's computer has the only one. It does not send to itself (a place at `127.0.0.1` or
`localhost` with its own port; under its tailnet name it would, and be answered that the files are there), and a place that does
not know the key, or does not take the name, is not asked again until the collector is started again. What it prints of a run it
reads in its own process: a run whose samples unpack to more than 32 MiB is kept and not read there. The developer's own runs go where `debug.json` says, as any
run does.

The collector and the Worker answer the same requests alike: `tests/debug-addresses.json` is sent to both
(`tests/run.sh debugsend`, and the Worker's tests in `cloud/`). Three answers are the collector's own:

| Answer | To |
|---|---|
| 200 `pisco debug collector: ready` | `GET /`: a way to see that it is reached |
| 421 | a request that asks for it by a name that is not this computer's (`127.0.0.1`, `localhost`) or a tailnet's (`*.ts.net`). `--host <name:port>` adds a name. A page in a browser cannot reach it under a name of its own |
| 403 | a request a page of another address made (its `Origin`) |

When a run's end has come, the collector prints what the run says, as `tools/debug-run.mjs` would.

## A kit

A test for another computer, as one archive: a Mac with other hardware, a PC with another GPU. Nothing is installed there: its
runs, and what a step writes in `{temp}`, stay in the kit's folder (`runs/`). Node keeps what it compiled of the hosts in the
system's temporary folder, as for any program it runs.

```sh
node tools/debug.mjs collect                                                          # this computer takes the runs, and hands the kit out
node tools/debug.mjs kit --for win32-x64 --to https://<this computer>.<tailnet>.ts.net:8460 horizon.steps.json
```

The second prints the line to paste on the other computer:

```sh
curl -f https://<this computer>.<tailnet>.ts.net:8460/kits/horizon-darwin-arm64.tgz | tar xz && ./horizon-darwin-arm64/run        # macOS, Linux
curl.exe -fo horizon-win32-x64.tgz https://.../kits/horizon-win32-x64.tgz; tar -xf horizon-win32-x64.tgz; .\horizon-win32-x64\run.cmd  # Windows
```

`curl` and `tar` leave no mark of a download on the files, so macOS asks nothing. No Docker: a container has no Metal.

**What it carries:** the Node that runs it (`packaging/toolchain.lock` names it by its sha256; fetched once into `~/tools/node`),
the hosts (`web/`), the native host's add-on for that computer with the libraries it loads from beside it
(`tools/build-native-gpu.sh [windows]` builds it; `--addon <file>` names another, of any name), the launcher, the steps of that
system, and what they name of what the steps file holds. `--node none`: the other computer's own Node runs it (24 or later);
`--node <program>`: that one, without Node's notice, which goes only with the lock's. A kit carries no key: it sends to the
collector whose address `--to` gives, which passes the runs on.

A folder is carried with the links in it, as long as they point inside it (a Mac's app is full of those). A link that points out
of the folder, or at nothing, is refused when the kit is made: a kit carries files. The archive does not name who made it.

**The steps file** says what to run, in order. Each step is a debug run of its own, tagged `kit`, `session` and `step`:

```json
{ "name": "horizon",
  "holds": { "image": "out/images/horizon", "check": "out/vulkan/wasm-vkrays/app.wasm", "check-exe": "out/vulkan/game/vkrays.exe",
             "expected": "fixtures/vulkan/rays-expected.txt", "game": "../horizon/build/windows" },
  "steps": [
    { "name": "rays test", "check": ["{check}", "{check-exe}"], "expect": "{expected}", "lines": "^vkrays: ", "times": 20, "most": 60 },
    { "name": "forest", "run": ["{image}", "--benchmark", "forest"], "each": { "rays": ["1", "0", "0", "1"] },
      "tags": { "benchmark": "forest" }, "env": { "SW_SAVES": "{temp}/saves" }, "environ": { "HORIZON_RAY_TRACING": "{rays}" },
      "add": { "report.json": "{temp}/saves/@game/benchmarks" }, "most": 240 },
    { "name": "the game itself", "outside": ["{game}/horizon-client.exe", "--benchmark", "forest"], "on": "win32" }
  ] }
```

| In a step | Is |
|---|---|
| `"run": [...]` | an app on the native host, recorded: what follows `tools/debug.mjs run` |
| `"check": [...]` | the same app `"times"` times, not recorded. A time is right when the lines `"lines"` finds of what it printed are those of the file `"expect"`, and it ended with 0. The run's log has every time; its end is 0 when all were right |
| `"outside": [...]` | a program of that computer: the real game, to compare with. `"cwd"`: the folder it runs in |
| `"each": { "<word>": [...] }` | the step once for each value, in that order: `{<word>}` is the value, and a tag of the run |
| `"on"` | only on those systems: `darwin`, `win32`, `linux` |
| `"tags"`, `"marks"`, `"add"` | as `--tag`, `--mark` and `--add`. A path of `"add"` may begin with `~`, the person's own folder. What `"copies"` put there keeps its age: of a folder a step adds, only a file the step itself wrote is taken |
| `"env"`, `"environ"` | the environment of the host or the program; the app's own (`SW_ENVIRON`) |
| `"most"` | seconds: it is ended when it takes longer (of a check, each time), with every program it started |
| `"level": "gpu"` | of a `"run"`: [how much it records](#levels), as `--level` |
| `"part": { "to-mark": "report", "last": 12 }` | the part of a run its figures are read of, as `--from-mark`, `--to-mark` and `--last` |
| `"copies": { "<a place in {temp}>": "<from>" }` | put there before it starts: a game's settings, in a home of its own |

`"holds"` names the files and folders the steps need, from the steps file's folder: `{<word>}` in a step is where the kit has it.
`{temp}` is a folder made for one run (in `runs/.temp/`) and removed after it. What is wrong in a steps file is said when the kit
is made, not on the other computer: also an app, an `"expect"` or a `"copies"` that is a path of this computer and no `{word}` of
`"holds"`, which the other computer would not have. A program of the other computer (`"outside"`) is named as it is there.
`node tools/debug.mjs steps <steps.json> [a step's name...]` runs the steps here, without a kit.

On the other computer `run` goes through the steps and says of each whether it was as it should be: an app that ended with 0 in
its time and left every file the step adds, a check with every time right. It ends with 0 when all were. `run "<a step's name>"`
runs that step alone. A Ctrl-C ends the step that runs, and the steps after it do not run. A collector that gives no answer is
waited for once, ten seconds: the steps after that one keep their runs in the kit, and `send` sends them when it answers again.
Where the runs came, a session is read by its tag:

```sh
node tools/debug-run.mjs --tag session=20261231-051234 out/debug-collected
```

**A kit holds the app.** It is made of a game's own files, so it goes to your own computers only: the collector hands kits out to
whoever reaches it, which behind `tailscale serve` is your tailnet. A kit is never put in this repository, nor on the Worker.

## A game in a page

The page's recorder is the native host's (`web/debug/record.js`), with what a page knows. It sends each file to the server the
page came from, which keeps the run as a collector does.

```sh
SW_DEBUG_RUN=out/debug-runs SW_DEBUG_TAGS=test=forest node tools/run-chrome.mjs out/<app>/app.wasm <exe>   # headless Chrome
node tools/serve.mjs 8080 <export> --runs out/debug-runs  # a server for a browser by hand: the page's address has &SW_DEBUG_RUN=1
node tools/debug-run.mjs out/debug-runs                  # the same reader
```

| In the page's address | Is |
|---|---|
| `SW_DEBUG_RUN=1` | record this run; or the run's own name, as `20261231-010203-abcdef`. `0` or nothing: no run. Anything else is said and the app does not start |
| `SW_DEBUG_TAGS=<name>=<value>,...` | its tags |
| `mark=<name>=<pattern>` | a moment: the first and every later line the app or the page printed that the pattern finds (more than once). The pattern is read as the address has it: a `+` is a `+`; write `&` as `%26`, `#` as `%23` and `%` as `%25` |
| `power=ac` or `battery` | the power source, for a browser that does not say it (only Chrome's kind does). It wins over what the browser says |
| `hitches=<ms>` | from how long a frame is a long one (50 ms; the native host's `SW_GPU_HITCHES` is not read by a page) |

To `tools/run-chrome.mjs` the last three are given as `PAGE='mark=...&power=...'`. A tag, a mark, a power or a run's name that
is none is said by the page before the app starts, and the app does not start (the page ends with 2), as on the native host.

A phone reaches the server through `tailscale serve`, as it reaches the page: `tools/serve.mjs` listens on this computer alone,
and takes runs only with `--runs`. A server that takes none refuses the first file, and nothing more is recorded: the game goes on.
The folder of `--runs` is none the server serves (it refuses one that is): what a page put there would come back as a page of
its address. In `tools/run-chrome.mjs`, `SW_DEBUG_RUN` names that folder of runs; on the native host the same variable names the
one run's own folder. With `URL=` the address is used as it is written, so the run is recorded when it has `&SW_DEBUG_RUN=1`
itself. `pisco run --chrome` from a kit records none: a kit has the server and not `tools/debug/`.

What a page writes differs in three things. It has no file to write at its end, so the log comes in parts,
`files/log-<number>.txt.gz`, one every 30 s. It does not know the process: a sample's `memory` has the app's own memory and the
page's heap where the browser says it, and no `cpu`. And no program beside it outlives it, so how a run ends depends on how the
page does:

| The page | The run has |
|---|---|
| its app ended | its last sample, the rest of the log, and `end.json` with the app's code |
| was stopped by `tools/run-chrome.mjs` (`DURATION`, `TIMEOUT`) while the app ran | the same, and `"stopped": true` in place of a code: the page ends the run before Chrome is closed (15 s for it) |
| was hidden (another tab, a locked phone) | a sample and the log so far, sent at that moment; the run goes on if the page is shown again |
| was left (closed, or another address) | `end.json` with `"left": true`, sent in a request that outlives the page: its last 512 marks and its last 20 lines, each cut at 200 characters, so that it stays under the 64 KiB such a request may be. The last sample and the last part of the log seldom come: Chrome 159 sent neither |
| was thrown away by the system while hidden, or crashed | no `end.json`: what came until it was hidden, or until the last sample and the last part of the log |

A page that is left sends its end first and the rest after, so the server prints `debug run: <folder> has its end` and the
reader may still say `(cut short)` of the same run: both are right. The reader says it of a page left before its first sample
too: what it drew is not there.

What the page says of its run, each once (`debug run: ...`, in the page's own log and the console):

| It says | When |
|---|---|
| `<run>: its files go to <address>` | the run began |
| `<address> refused files/start.json (404: is it tools/serve.mjs --runs?): nothing more is recorded` | the server takes no runs |
| `... (421: its server takes runs as 127.0.0.1, localhost or a tailnet's name only)` | the page was opened under another name of the computer (`my-mac.local`, an address of the network): `tools/serve.mjs` has no option for more names |
| `<address> has a run named <run> already: nothing more is recorded` | the address named a run that is there: a page loaded again with the same name |
| `<address> does not take the files: nothing more is recorded` | 256 files wait for a server that does not answer |
| `<address> takes no file as large as <file>: it is left out` | one file is over the server's size for it; the run goes on |
| `<run>: all of it is sent` or `not all of it is sent (<n> files are left)` | the app ended. It waits up to 10 s for the server before the page reports the app's end |

The server keeps nothing more with less than 1 MiB free on the runs' disk (a collector asks for 1 GiB).

Only what the app printed and what the page said through its own log are in the log: not the browser's console, and not what
the page said before the run was opened (a browser without WebGPU says so before that). A part of the log holds 20,000 lines
and 4 MiB at most; the lines beyond are counted in `end.json`. A line longer than 65,536 characters is cut there (the launcher
cuts such a line into lines). A file the server finds too large is left out and said, and the run goes on. The run begins when
the app's files are fetched and compiled: that time and the page's lines until then are not in it.

A debug run turns on the page's timing of long frames (from 50 ms), in the page and its workers, and with it the line the page
writes to the console for each (`gpu: a frame of 95 ms ...`). What that costs in a page was not measured: the cost under "What
it costs" is the native host's.

It is masked as the native host's is, with one difference: a page does not know this computer's names, so only the folder below
`Users` or `home` in a path is written as `~`.

## The files

They are named as the Worker names them. A file has its name once it is whole.

| File | When | Holds |
|---|---|---|
| `files/start.json` | at the start | the tags, the app (name, version, its image's digest), its arguments, the settings below, the computer: system, processor, threads, memory, load, Node's version |
| `files/gpu.json` | when the app opens its GPU | its name, driver and back end, whether it has ray queries, the window's screen |
| `samples/<number>.json.gz` | every 10 s, and at the end | below |
| `files/machine.json` | the launcher, at the start; a page, once the browser has said its power | `power`: whether the computer is on its charger (`ac`) or its battery, and how full that is; `nvidia`: an NVIDIA card's name, driver, watts and degrees, as `nvidia-smi` says them, and only where there is one. `power` is null where the system's own tool does not say. A page's has `power` alone |
| `files/log.txt.gz` | the launcher, at the end | what the app and its host printed, a line each: `<ms since the run began>`, a tab, `1` (its output) or `2` (its errors), a tab, the line. Of more than 16 MiB, the first 4 and the last 12 |
| `files/log-<number>.txt.gz` | a page, every 30 s, when it is hidden and at the end | the same lines, in parts: `1` is what the app printed, `2` what the page said in its own log. Of more than 20,000 lines or 4 MiB in a part, the first |
| `files/<name>` | the launcher, at the end | a file `--add` named, as it is |
| `files/end.json` | the launcher, last; a page writes its own | `code` and `signal`: how the app ended; `seconds`; `marks`: `{ name, at }`, the moments `--mark` found, in ms since the run began; `log`: its lines, and how many were left out; `added`; `power` again; `note`; `last`: its last 20 lines when it did not end with 0, each cut at 2,000 characters; `failed`: why it did not start (in a page's run: what its host said of a crash). `ended` and `seconds` are of the moment the app ended; `late`: the seconds `--most` gave it, when it was ended for taking longer; `part`: the part its figures are read of. `marks_left_out`: the moments beyond the 4,096 kept. A page's own: `left` or `stopped` in place of a code ("A game in a page") |

The first three are the recorder's: a run made by hand has only them. A run without `gpu.json` never drew. A run whose last sample
has no `"last": true` was cut short, and up to 10 s of it are lost: `end.json` then says how the app ended. A run without `end.json`
had no launcher, or the launcher itself was ended; a page's, when the page was thrown away or crashed.

A `start.json` with `"launcher": true` is the launcher's own: of a program of this computer (`"outside": true`), or of an app that
ended before its host could write one (with the settings it was started with). One with `"page": true` is a page's: its
`computer` is what the browser says (`system`; `agent`, the whole of its name for itself; `threads`; `memory`, which a browser
rounds and caps at 8 GiB; `screen` and `ratio`), and its settings are those of its own list that the page's address has:
`SW_CLOCK`, `SW_PACE`, `SW_ENVIRON`, `scale`, `aniso`, `present`, `pipelines`, `warmup`, `foresight`, `pieces`, `storage`,
`without`, `pace`, `hitches`.

Of a sample, times are milliseconds since the run began (`start.json`'s `began`) unless said otherwise:

| Field | Is |
|---|---|
| `from`, `to` | the time it covers: since the sample before, and the first since the app opened its GPU (`gpu.json`'s `at`) |
| `frames` | the frames the app gave. `from`: the moment the first is counted from; `each`: how long after the one before each came, in hundredths of a millisecond |
| `shown` | the same for the frames the window showed; only with `SW_WINDOW` |
| `page`, `cpu` | in that time, how long the page's thread was busy, and the processor time of the whole process. Not in a page's run: a browser says neither |
| `memory` | bytes: the process's (`process`; null in a page's run), the app's own memory (`app`), and in a page what its scripts hold (`heap`), where the browser says it |
| `long` | the frames of 50 ms and more (`SW_GPU_HITCHES` sets another length; in a page, `hitches=` in its address), each with [what it waited for](rendering.md#a-long-frame-named) |
| `total` | counted since the run began, so that a lost sample loses no count: frames, draws, dispatches, errors by kind, pipelines and waits for them, structures for rays, sound |
| `total.load` | level `gpu`: ms since the app opened its GPU. `thread`: what each of the add-on's threads spent, by kind; `gpu`: `busy`, the GPU's own time, and its `submissions`, or null where the GPU gives no times; in the last sample with `SW_GPU_LOAD=2`, `by`: the 40 pipelines it spent most on, each `[name, times, ms]` |

Every frame's time is kept, not percentiles: those of 10 s cannot be put together into one for a run.

## What is in them of the person

The settings kept on the native host are `SW_GPU_BACKEND`, `SW_GPU_NAME`, `SW_GPU_RAYS`, `SW_GPU_HITCHES`, `SW_GPU_LOAD`, `SW_WINDOW`, `SW_DISPLAY`, `SW_CLOCK`,
`SW_PACE` and `SW_ENVIRON` (what the app is given as its environment: no secret belongs there). The app's files, its saves and its
shaders are not in them, but for one thing: a run with `SW_GPU_LOAD=2` has the names of the app's shaders in its last sample
(`total.load.by`), masked as a line is. A page keeps its own list ("The files", above).

Who the person is, is written as `~` where that can be told: this computer's own names (its user, the user's folder, the computer)
wherever they stand as a word, and of anybody else the folder below `Users` or `home`, as far as its name's first space. A name
that is also a word is masked as the word too: a user called `ray` has `~ tracing` in their logs. A name written another way stays,
and so does one of fewer than three letters and one that names nobody (`root`, `admin`, `user`, `runner` and the like).

It is done where a computer or an app wrote the text: the app's arguments, the settings, what was printed, why an app did not
start, the note. The run's own words are left as they are, whoever the person is: its format, the tags, the name of a mark, of a
file, of the app. A tag is the developer's to write.

The launcher adds what the app printed, which is the app's to say: a game may print a player's name, or a path. It is masked in the
same way and no further. A file `--add` names is sent as it is: add only what may be read by whoever reads the place. A picture of a
game is the game's: it goes to a place, never into this repository.

## What it costs

Nothing that could be measured. Horizon's own benchmark (its forest, 2560x1440, no window, an M1 on power, 2026-12-30), four runs with the
recording and four without, in turns. (The flight began before the land was there, as `--in-frame` was not given: the numbers compare the two, and
say nothing of Horizon's speed.)

| Mean of four (least to most) | Without | With |
|---|---|---|
| frames a second | 357 (349 to 364) | 364 (355 to 374) |
| the slowest 1 %, frames a second | 69 (61 to 76) | 71 (62 to 78) |
| 99 % of the frames within, ms | 9.8 (9.1 to 10.8) | 9.2 (8.4 to 10.3) |
| the longest, ms | 74 (62 to 84) | 71 (54 to 103) |

By itself, noting a frame takes 0.07 µs, and a sample of 3,500 frames is made in 0.03 ms (the longest of 40: 0.43 ms). It is packed and written
on other threads. A sample was 3 to 6 KB.

The launcher beside the app costs nothing that could be measured either. Six flights each, in turns, the same day: with the
launcher sending to a collector on the same computer, Horizon's own report gave 344 to 368 frames a second (mean 359); started
directly, 349 to 378 (mean 362). The difference is within what one flight differs from the next.

Nor does level `gpu` on an M1, where the meter has the threads' timers and no GPU times: three flights each, in turns
(2026-12-31, the 12 s before the report), 376, 384 and 345 frames a second without the level and 379, 384 and 375 with it. What
it costs where the GPU gives times is not measured.

It says what the app says: of the 4,122 frames of one flight Horizon gives a middle of 2.23 ms and 99 % within 10.82 ms, the recording
2.19 and 10.67. (Horizon counts from its own side of the queue, and its longest frame was 76 ms where the recording has 58.)

## Not there yet

- The GPU's own time on an Apple GPU: the meter would have to take it from the passes' begin and end, as the page's back end
  does. And a run of level `gpu` on a GPU that gives times: the kit's step for the Windows computer is how (`"level": "gpu"`).
- The time by pipeline after the app let a pipeline go: the meter counts by a number that is given again.
- Level `gpu` in a page. The page's back end times passes only for an app's own timestamps (`web/gpu/times.js`), which is where
  a meter for every frame would go.
- Level `trace`: our own spans kept in memory for some seconds and written as a file Perfetto opens, and in a page Chrome's own
  trace beside it (`TRACE=` of `tools/run-chrome.mjs` records one now, by hand). A trace slows the app, so the seconds it covers
  will be a marked part of the run that the reader leaves out of its figures.
- Level `capture`: a frame's GPU commands. `tools/run-chrome.mjs` and the native host each capture by hand now.
- A page's run goes to the page's own server only. Sent on from there by hand: `node tools/debug.mjs send <its folder>`.
- A page in a browser by hand on a phone was not tried yet: headless Chrome on a Mac was. What a phone does with a hidden
  page (how long it lets it send, when it throws it away) is therefore read from the browsers' documents, not seen.
- Traces, and what holds the game's own data (a frame's GPU commands): they will go to a developer's computer only.
