# Debug runs: how an app ran, recorded

For development. `SW_DEBUG_RUN=<folder>` has the [native host](native-host.md) write down how a run went: each frame's time, and
its own counters. It writes files and opens no connection. PISCO Play and `pisco run` never set it. A launcher of its own, which
is not there yet, will start an app with it and send the files to the [debug Worker](../cloud/README.md#debug-runs).

```sh
SW_GPU=native SW_DEBUG_RUN=out/runs/1 SW_DEBUG_TAGS=benchmark=forest,rays=0 node web/run-node.mjs <image> [arguments]
node tools/debug-run.mjs out/runs/1 out/runs/2           # their frames, a run beside the other
node tools/debug-run.mjs --from 12 --to 24 out/runs/1    # a part of it, in seconds since it began
```

The folder is a new one for each run: one with a run in it is refused.

**Tags** tell a run from another: `<name>=<value>`, separated by commas. A name is small letters, digits and `-`, 32 at most; a value
is up to 64 characters without a comma. They are what the person says of the run. What the host found is beside them: whether the GPU has
ray queries (`gpu.json`), and whether structures for rays were built at all (`total.rays` of a sample). A run tagged `rays=1` in which none was
built traced nothing.

## The files

They are named as the Worker names them. A file has its name once it is whole.

| File | When | Holds |
|---|---|---|
| `files/start.json` | at the start | the tags, the app (name, version, its image's digest), its arguments, the settings below, the computer: system, processor, threads, memory, load, Node's version |
| `files/gpu.json` | when the app opens its GPU | its name, driver and back end, whether it has ray queries, the window's screen |
| `samples/<number>.json.gz` | every 10 s, and at the end | below |

A run without `gpu.json` never drew. A run whose last sample has no `"last": true` was cut short, and up to 10 s of it are lost.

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
- When a benchmark's scene begins and ends within the run. Horizon loads before its flight and draws on after it, so a tag alone does not say
  which frames are the flight's.
- Pictures and the log. The launcher will send them.
