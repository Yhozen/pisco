# Debug runs: how an app ran, recorded

For development. A debug run is a folder of files that say how an app ran: each frame's time, the host's own counters, what the app
printed, how it ended. One thing makes it, one thing sends it, and every place that takes it has the same addresses:

- **The recorder** is in the [native host](native-host.md): `SW_DEBUG_RUN=<folder>` has it write the run down. It writes files and opens no
  connection.
- **The launcher**, `tools/debug.mjs`, starts an app with the recorder, keeps what only a program outside the app can know, and sends
  the run's files as they come.
- **The places** are the [debug Worker](../cloud/README.md#debug-runs) and a developer's own computer, which a **collector** makes one.

PISCO Play and `pisco` never set the variable, never start the launcher, and send nothing.

```sh
node tools/debug.mjs run --tag benchmark=forest --tag rays=0 <image> [arguments]   # a run, sent to the places of ~/.pisco/debug.json
node tools/debug.mjs collect                                                       # this computer takes runs, in out/debug-collected
node tools/debug-run.mjs out/debug-collected/<run> <another>                       # their frames, a run beside the other
node tools/debug-run.mjs --from 12 --to 24 <run>                                   # a part of it, in seconds since it began
```

**Tags** tell a run from another: `<name>=<value>`. A name is small letters, digits and `-`, 32 at most; a value is up to 64
characters without a comma. They are what the person says of the run. What the host found is beside them: whether the GPU has ray
queries (`gpu.json`), and whether structures for rays were built at all (`total.rays` of a sample). A run tagged `rays=1` in which
none was built traced nothing.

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
| `--add <name>=<path>` | after the app ended, the file at the path is kept in the run as `files/<name>`: the app's own report, a picture. Of a folder, its newest file |
| `--to <url>`, `--key <file>` | a place, and the file with its key if it asks for one; more than once. Without `--to`: `--places <file>`, else `debug.json` in PISCO's home folder |
| `--runs <folder>` | where runs are kept |

**Why a program of its own sends.** A driver that crashes takes the app's process with it. The launcher is still there: it has the
last lines the app printed, how it ended, and sends what the recorder had written. A key is read by the launcher and never enters the
app's process or its environment.

**A program of this computer** (`--outside`) is not recorded, since no host of pisco's runs it: its run has what it printed, its
marks, its end and the files added. The frames of the real game are in its own report, which `--add` keeps.

A run that could not be sent stays in its folder, and goes with the next run or with `send`. A run made by hand
(`SW_DEBUG_RUN=<folder> node web/run-node.mjs ...`) is sent by `send <folder>`, under a name made from when it began.

## The places

A place takes one file of one run at `PUT /runs/<run>/samples/<number>.json.gz` or `PUT /runs/<run>/files/<name>`, and answers as
the [Worker's page](../cloud/README.md#debug-runs) says: kept, there already, later, or refused. `<run>` is when the run began, UTC,
and some chance: `20261230-141502-a1b2c3`. A sample is 256 KiB at most, a file 8 MiB. A file that is there is never replaced.

```json
{ "to": [{ "url": "https://<your computer>.<tailnet>.ts.net:8460" },
         { "url": "https://pisco-debug.rccpr.tech", "key": "debug-key" }] }
```

That is `debug.json`: the places, each with the file its key is in (beside `debug.json`, or a whole path). A key goes over https only.
The sender asks each place for each file once it is whole, `start.json` first and `end.json` last, and writes down what the place
answered beside the run (`sent/`). What a place puts off (too many at once, no answer) is asked again, later each time; what it
refuses is said and not asked again; a file larger than a place takes is never sent. Two minutes after the app's end the launcher
leaves, and what is left goes the next time.

**The collector** makes a developer's computer a place:

```sh
node tools/debug.mjs collect [--port 8460] [--runs out/debug-collected]
tailscale serve --bg --https=8460 http://127.0.0.1:8460    # for the other computers of your tailnet
```

It listens on this computer alone, asks for no key and counts no rate: who else reaches it is the tailnet's to say. It keeps a run as
its sender has it, `<run>/files/` and `<run>/samples/`, which `tools/debug-run.mjs` reads. With places of its own (`--to`, `--places`
or `debug.json`) it passes what comes on to them: the test computers then need no key, and the developer's computer has the only one.
With less than 1 GiB free it keeps nothing more, and says later.

The collector and the Worker answer the same requests alike: `tests/debug-addresses.json` is sent to both
(`tests/run.sh debugsend`, and the Worker's tests in `cloud/`).

## The files

They are named as the Worker names them. A file has its name once it is whole.

| File | When | Holds |
|---|---|---|
| `files/start.json` | at the start | the tags, the app (name, version, its image's digest), its arguments, the settings below, the computer: system, processor, threads, memory, load, Node's version |
| `files/gpu.json` | when the app opens its GPU | its name, driver and back end, whether it has ray queries, the window's screen |
| `samples/<number>.json.gz` | every 10 s, and at the end | below |
| `files/machine.json` | the launcher, at the start | `power`: whether the computer is on its charger (`ac`) or its battery, and how full that is; `nvidia`: an NVIDIA card's name, driver, watts and degrees, as `nvidia-smi` says them. Each is null where the system's own tool does not say |
| `files/log.txt.gz` | the launcher, at the end | what the app and its host printed, a line each: `<ms since the run began>`, a tab, `1` (its output) or `2` (its errors), a tab, the line. Of more than 16 MiB, the first 4 and the last 12 |
| `files/<name>` | the launcher, at the end | a file `--add` named, as it is |
| `files/end.json` | the launcher, last | `code` and `signal`: how the app ended; `seconds`; `marks`: `{ name, at }`, the moments `--mark` found, in ms since the run began; `log`: its lines, and how many were left out; `added`; `power` again; `note`; `last`: its last 20 lines when it did not end with 0; `failed`: why it did not start |

The first three are the recorder's: a run made by hand has only them. A run without `gpu.json` never drew. A run whose last sample
has no `"last": true` was cut short, and up to 10 s of it are lost: `end.json` then says how the app ended. A run without `end.json`
had no launcher, or the launcher itself was ended.

A `start.json` with `"launcher": true` is the launcher's own: of a program of this computer (`"outside": true`), or of an app that
ended before its host could write one.

Of a sample, times are milliseconds since the run began (`start.json`'s `began`) unless said otherwise:

| Field | Is |
|---|---|
| `from`, `to` | the time it covers |
| `frames` | the frames the app gave. `from`: the moment the first is counted from; `each`: how long after the one before each came, in hundredths of a millisecond |
| `shown` | the same for the frames the window showed; only with `SW_WINDOW` |
| `page`, `cpu` | how long the page's thread was busy, and the processor time of the whole process |
| `memory` | bytes: the process's, and the app's own memory |
| `long` | the frames of 50 ms and more (`SW_GPU_HITCHES` sets another length), each with [what it waited for](rendering.md#a-long-frame-named) |
| `total` | counted since the run began, so that a lost sample loses no count: frames, draws, dispatches, errors by kind, pipelines and waits for them, structures for rays, sound |

Every frame's time is kept, not percentiles: those of 10 s cannot be put together into one for a run.

## What is in them of the person

The settings kept are `SW_GPU_BACKEND`, `SW_GPU_NAME`, `SW_GPU_RAYS`, `SW_GPU_HITCHES`, `SW_WINDOW`, `SW_DISPLAY`, `SW_CLOCK`,
`SW_PACE` and `SW_ENVIRON` (what the app is given as its environment: no secret belongs there). The name of a home folder is written as `~`. The
computer's name, the app's files, its saves and its shaders are not in them.

The launcher adds what the app printed, which is the app's to say: a game may print a player's name, or a path. A home folder's name
is `~` there too. A file `--add` names is sent as it is: add only what may be read by whoever reads the place. A picture of a game is
the game's: it goes to a place, never into this repository.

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

It says what the app says: of the 4,122 frames of one flight Horizon gives a middle of 2.23 ms and 99 % within 10.82 ms, the recording
2.19 and 10.67. (Horizon counts from its own side of the queue, and its longest frame was 76 ms where the recording has 58.)

## Not there yet

- How busy the GPU and the add-on's thread are.
- A game in a page: the recorder is the native host's.
- A package for a test on another computer: the launcher, an app and what to run, in one archive.
- Traces, and what holds the game's own data (a frame's GPU commands): they will go to a developer's computer only.
