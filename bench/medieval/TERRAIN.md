# Terrain edit benchmarks

The [4K benchmark report](../../docs/terrain-progress.html#latest) covers the latest three runs of all nine replays on the M4 Max, including moving cameras. It compares wall times with the earliest complete traces and lists misses for each action. The measurements below document the original experiments.

**The 8.3 ms ceiling failed.** On the M6 the river bend fell from 66.58 ms to 22.73 ms per frame by revision `6b04f431c`. Every measured frame in that replay still missed the ceiling. Even holding the view without input cost more than 8.3 ms. On the M4 Max the 256-point bend fell from 72.98 to 26.30 ms. These are wall means across three 96-frame bends per configuration.

## Reproduction

Build from the repository root. These commands use the arm64 Darwin executable. Choose an empty directory for each sweep. Each trial starts a fresh process, so all scene and editor state comes from the checked-in fixture.

```sh
bake3 bench/medieval --cfg release --local-env
exe=.bake/local_env/build/bench_medieval/arm64-Darwin-release/bench_medieval
BOX_TERRAIN_TRACE=river.csv "$exe" --headless --async-loads etc/scenes/pcg-medieval/run-terrain.flecs
BOX_TERRAIN_TRACE=town.csv "$exe" --headless --async-loads etc/scenes/run-town.flecs
python3 bench/medieval/terrain.py "$exe" sparse registered
python3 bench/medieval/terrain.py "$exe" junction density
python3 bench/medieval/terrain.py "$exe" areas overlap
python3 bench/medieval/terrain.py "$exe" rivers points
```

The driver accepts a subset after the series name, e.g. `points 16 256`, and defaults to three trials per value. It changes constants in temporary scene files beside the authored fixtures so relative includes work. Exit 0 requires all four timelines within budget. Exit 2 indicates measured overruns. Other exit codes indicate a failed run. For the original three controls use the [existing commands](README.md) without `--async-loads`.

| Replay | Authored inputs and measured actions |
| --- | --- |
| [A](../../etc/scenes/pcg-medieval/run-terrain.flecs) | Autumn, town seed 31, river 9, forest 11, house 12. At height 21 hold selection, bend, translate river, forest and house, move mask and mound, deselect. Each takes 96 frames, with 20 frames between actions. |
| [Lifecycle](../../etc/scenes/pcg-medieval/run-life.flecs) | Common camera on A. Eight create, move, resize and delete cycles each for river, road and four planting tools. Phases pool all six tools. |
| [B](../../etc/scenes/pcg-medieval/run-city.flecs) | Fixed district layout, 32 m tiles. Interior, seam, corner, then opacity with painting and erasing. Sweep remote registration, local layer count or area count independently. |
| [Remote changes](../../etc/scenes/pcg-medieval/run-remote.flecs) | B with the last remote material removed, replaced, removed and restored every 24 frames during the drag. |
| [C](../../etc/scenes/run-town.flecs) | Complete town with its authored seeds. The castle lane crosses the tile edge. Width, priority, falloff, paving, bank and slope edits follow, then camera travel while dragging. |
| [D](../../etc/scenes/pcg-medieval/run-paths.flecs) | Five levels, town seed 31, bend 9 and crossing 13. Bend, translate, change section, insert and remove a point, edit the end, close and reopen, cancel, undo and redo, travel, alternate between clusters, teleport, change the seed, delete and return. |

All runs warm up for 600 frames, keep the visual effects of their scene, use an unpaced 3840 × 2160 headless surface and collect WebGPU timestamps on Metal. The [camera script](../../etc/scenes/pcg-medieval/cfg/terrain-camera.flecs) holds height 48 for 180 frames without and then with selection, orbits at 12 and 108, zooms and returns to 48. The runner checks the actual surface, phase counts and packet IDs. It fails on missing or truncated timing. Keep wall intervals, main CPU work, render CPU work and GPU busy time separate because they overlap.

| Trace host | Hardware | OS | Compiler |
| --- | --- | --- | --- |
| minime | Apple M6, 12 GPU cores | macOS 27.0, 26A425 | Apple Clang 21.0.0 |
| local | Apple M4 Max, 40 GPU cores | macOS 15.7.4, 24G517 | Apple Clang 17.0.0 |

Both used Bake's release mode with `-O3 -DNDEBUG -flto=thin`, C11 and Flecs `9af1cb2b04`. Each host ran its GPU workloads serially. Local system activity can affect outliers. A four-second CPU sample during the second 256-point trial at `684eb5ad0` located the placement cost. The other two trials averaged 72.29 and 72.06 ms on the main thread. All three are included.

## A · Where the time went

M6 bend means in milliseconds. The control column sums the named GPU stack, pins, palette, weights and deficit labels. GPU timing attributes overlapping passes by timestamp order. These label sums are already included in GPU busy. The last two columns are peaks across the three trials.

| Revision | Change | Wall | Main | Render | GPU | Control | Max wall | Passes |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `5e82cc5a7` | Instrumented original resolver | 66.58 | 15.12 | 9.33 | 71.80 | 46.55 | 76.88 | 259 |
| `857e02410` | Compact material lanes | 45.67 | 15.99 | 9.74 | 45.64 | 20.34 | 54.44 | 259 |
| `a48b11a78` | Compute batches and combined weights and deficit | 30.36 | 14.75 | 5.08 | 28.90 | 0.80 | 36.13 | 94 |
| `92122d26d` | Local path dirtiness | 29.81 | 14.89 | 4.97 | 28.79 | 0.71 | 36.36 | 90 |
| `6210ff840` | Placement, water index and graph reuse | 29.74 | 12.61 | 4.87 | 28.71 | 0.70 | 34.66 | 90 |
| `9c94698c3` | Headroom scheduling with counters | 21.35 | 12.07 | 3.51 | 22.73 | 0.07 | 26.48 | 48 |
| `a33912dd4` | Increase progress under backlog | 23.59 | 12.90 | 4.13 | 24.82 | 0.18 | 30.11 | 56 |
| `17e98442a` | Independent rule images and corrected uneven lane groups | 23.22 | 12.44 | 4.20 | 24.30 | 0.19 | 28.90 | 56 |
| `6b04f431c` | Placement culling, query and publication changes | 22.73 | 11.45 | 4.11 | 23.19 | 0.24 | 28.31 | 56 |

Compaction reduced mean wall time by 31.4%. Compute reduced it another 33.5%. The first scheduler cut wall time by 28.2% against `6210ff840` while leaving up to 48 tiles pending. At `a33912dd4` it resolved 4.18 tiles per frame on average, up from 0.99, with 44 pending at peak. This tradeoff matters when interpreting the lower timing. The old profiler could only record 128 passes and would have truncated the original run.

## D · Path length and placement

M4 Max means in milliseconds, with peak wall interval across all three trials. The first three rows use the same 64-point replay. The three follow-up 256-point trials include queue instrumentation, deferred height publication and query scheduling as well as the placement optimization in `3243c2f5f`.

| Revision | Points | Change | Wall | Main | Render | GPU | Max wall |
| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: |
| `17e98442a` | 64 | Starting point | 29.24 | 29.22 | 4.73 | 10.62 | 31.90 |
| `4fdaef90c` | 64 | Compact CPU queries and shared water vertices | 24.72 | 24.70 | 4.04 | 10.58 | 27.82 |
| `43229d081` | 64 | Reuse section data and skip out-of-chunk samples | 17.27 | 17.26 | 3.97 | 11.34 | 19.98 |
| `684eb5ad0` | 16 | Length sweep | 10.68 | 10.66 | 4.01 | 10.47 | 14.32 |
| `684eb5ad0` | 64 | Length sweep | 17.26 | 17.24 | 4.03 | 10.02 | 21.44 |
| `684eb5ad0` | 256 | Length sweep | 72.98 | 72.96 | 4.67 | 10.48 | 94.91 |
| `6b04f431c` | 256 | Restrict candidate stations to the chunk | 26.30 | 26.28 | 4.22 | 9.76 | 32.66 |
| `8c87c2ba5` | 16 | Follow-up with palette changes | 10.08 | 10.06 | 3.78 | 9.85 | 12.48 |

The 64-point improvements reduced wall means by 15.5% and 30.1% in sequence. The 256-point comparison reduced the wall mean by 64.0%. For the latter, a point drag requested 15.83 tile updates per frame versus 68.00 for translation. The oldest pending CPU edit reached five frames during the bend, twelve during translation and fourteen when alternating clusters. The last four convergence samples had zero queued controls and CPU edits in all three runs. The largest interval across the full 256-point workload was 174.74 ms.

## B · Sparse palettes and dense junctions

At `17e98442a` each M6 interior drag had one stationary input followed by 95 changed frames. Every changed frame resolved one tile, four candidate lanes, 9,490 samples, 80 cells and seven dispatches. This held for all 1,140 changed frames across 8, 16, 32 and 64 registered materials. Wall means were 10.09, 10.09, 10.08 and 10.09 ms respectively. The 64-material configuration uses global IDs 0, 7, 23 and 58 in the interior. Lanes count candidate IDs for each resolved tile. They do not measure nonzero values after compositing.

The final M6 repeat at `8c87c2ba5` retained the same four lanes, 9,490 samples and seven dispatches on all 1,140 changed frames. The four wall means were 10.19, 10.20, 10.17 and 10.21 ms.

The separate local density series held registration at 64. With one candidate, the control stayed constant and skipped the resolve. All other densities resolved 9,490 samples per changed frame. At 64 the stack crossed the image limit per pass. The resulting extra dispatch per level is visible in the counters.

| Candidates | Dispatches per changed frame | GPU stack mean | Wall mean | Wall max | Wall misses |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 0 | 0.000 | 9.22 | 10.12 | 245 |
| 2 | 5 | 0.066 | 10.08 | 11.58 | 288 |
| 3 | 5 | 0.070 | 10.06 | 11.57 | 287 |
| 4 | 5 | 0.072 | 10.02 | 11.61 | 287 |
| 5 | 5 | 0.074 | 10.07 | 11.65 | 288 |
| 8 | 5 | 0.102 | 10.11 | 11.67 | 288 |
| 15 | 5 | 0.124 | 10.29 | 11.88 | 288 |
| 16 | 5 | 0.138 | 10.31 | 11.85 | 288 |
| 17 | 5 | 0.145 | 10.33 | 11.82 | 288 |
| 31 | 5 | 0.213 | 10.44 | 11.98 | 288 |
| 32 | 5 | 0.213 | 10.41 | 11.95 | 288 |
| 33 | 5 | 0.235 | 10.42 | 11.89 | 288 |
| 64 | 7 | 0.438 | 9.08 | 10.54 | 285 |

At fixed density four the M4 Max ran the interior drag at eight and sixteen overlapping areas at `13f4c63aa`. Their means were 6.85 and 6.86 ms, with zero and two wall misses respectively. The second case used seven dispatches per changed frame versus five at eight. For sixteen areas the runner moves the fifteenth stationary overlay away before the paint phase so painting still fits under the area limit.

### Rebinding during input

The first local replay at `fc00e3105` exceeded the timestamp capacity during the rebind. It was rejected and contributes no timing data. Copying unchanged palette slices and encoding duplicate sources once made it possible to capture every packet. Restricting the binding to material IDs needed by drawn tiles, while preserving IDs during pending changes, cut the mean wall interval a further 24.1%. The numbers below cover only the interior mask phase. Other phases of the same run still missed.

| Revision | Frames | Wall mean | Max wall | Wall misses | Main mean | Render mean | GPU mean | Peak passes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `bfc6fa63b` | 288 | 8.89 | 37.51 | 126 | 0.48 | 1.72 | 8.63 | 62 |
| `8c87c2ba5` | 288 | 6.75 | 8.10 | 0 | 0.47 | 1.50 | 6.76 | 34 |

## All workloads

The M6 rows below pool all measured phases, including transitions. The controls at `a33912dd4` keep the original 980 frames per run. Terrain fixtures at `17e98442a` include the convergence tail. The 551 ms render spike occurred at frame 1986 in the first town trial during the bank edit. It remains in the results.

| Fixture | Frames | Wall misses | Max wall | Max main | Max render | Max GPU | Convergence frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| A | 2,736 | 2,736 | 29.10 | 18.02 | 6.14 | 26.69 | 4, 4, 4 |
| Lifecycle | 7,335 | 6,564 | 42.44 | 24.00 | 13.83 | 30.73 | 5, 5, 5 |
| B | 3,900 | 2,954 | 13.47 | 0.89 | 6.14 | 12.47 | 12, 12, 12 |
| C | 4,922 | 4,098 | 551.03 | 36.59 | 551.02 | 40.81 | 64, 65, 65 |
| D, 64 points | 5,172 | 4,859 | 64.40 | 64.39 | 11.60 | 24.08 | 4, 4, 4 |
| Geometry | 2,940 | 2,447 | 198.05 | 49.57 | 198.04 | 28.40 | Fixed duration |
| Interactions | 2,940 | 2,821 | 237.12 | 18.88 | 224.98 | 52.30 | Fixed duration |
| Plots | 2,940 | 2,208 | 50.73 | 25.36 | 7.72 | 46.72 | Fixed duration |

## Reading the traces

The [progress report](../../docs/terrain-progress.html) compares the nine replays at 4K. The summary includes both original trials and follow-up sweeps. For any set of rows, divide the sum of `wall_below` by the sum of `frames` for the share strictly below 8.3 ms. Use `all_within` for frames where wall, main CPU, render CPU and GPU each took at most 8.3 ms.

The five original archives retain 189,784 measured frames from 144 valid runs, three for each of 48 configurations. Every phase count was checked against the corresponding log.

[Per-trial phase statistics](results/summary.csv) include counts, means, nearest-rank percentiles, maxima, misses over 8.3 ms and worst packet IDs. Each timeline lists the three highest GPU labels on its worst frame. The original archives group `revision-scene-trial.csv` files and matching runner logs by host. The [latest sweep](results/175c79242.tar.xz) uses `M4-Max/runN-scene.csv` and a matching log for each of the 27 runs. To regenerate the summary, run

```sh
python3 bench/medieval/summarize.py bench/medieval/results/*.tar.xz > bench/medieval/results/summary.csv
```

* [Milestones](results/terrain.tar.xz) cover the eight A revisions, controls, additional fixtures and local 64-point comparisons.
* [Path length](results/length.tar.xz) covers the local length sweep and the subsequent 256-point trials.
* [City](results/city.tar.xz) covers remote registration, local density, overlapping areas and live remote changes. The 64-material registration baseline is the `city` fixture in the milestone archive.
* [Follow-up](results/followup.tar.xz) covers A after the placement changes and B after restricting terrain material binding.
* [Short path](results/short.tar.xz) covers the 16-point D repeat after the palette changes.

The first captures have GPU timings and terrain status. Counters added later have blank fields in the earlier summary rows. A missing GPU label contributes zero milliseconds. `bytes` is the terrain status estimate, `scratch` the peak occupied control scratch bytes in the packet, and `wait` the load panel GPU wait. `pending` is the main thread's terrain status. `queued` counts GPU tile controls still waiting to be recorded. `readbacks` counts outstanding control and deficit transfers. `samples` counts logical window texels. A uniform control can skip reading those texels.

At `6b04f431c` the trace includes the main thread generation, dirty tile requests, replacements of queued requests, CPU queue length, age of its oldest entry in frames, oldest and newest input generation submitted by the CPU, phase timings for modifiers, biomes, tiles and queries, matching GPU control keys, height transfer bytes and query residency. During convergence the runner waits for terrain status, query residency, CPU edits, GPU control work and readbacks to clear. It counts four quiet frames and then drains at least 32 more for timestamp delivery. Earlier captures measured terrain status alone, and the first captures used a fixed timestamp drain.

In newer traces, `gpu_gap` measures the time from the previous packet’s last GPU pass to this packet’s first GPU pass. The value is signed so overlapping passes remain visible. The field stays empty when the previous timing is missing. `timing_age` counts frames from extraction to the benchmark receiving the packet’s timestamps. It includes the readback delay.

## Limits of the evidence

The timing target is unmet. The overlap driver covers 1 through 16, with dedicated captures at 8 and 16 and a single overlay in the density sweep. The full matrix was not run at every revision. GPU work still covers whole affected tile windows. Reusable rule images stop some propagation, but arbitrary intermediate layer checkpoints and a complete regional dependency graph are absent. Long paths still incur whole-path costs for arc and water geometry. The scheduler reserves progress under overload and cannot guarantee 8.3 ms when the rest of the scene already consumes the frame. Placement, vegetation, water and graph execution have costs outside its admission estimates.

Queue counts track CPU tile edits and GPU work at packet granularity. They cannot prove the first visible pixel of every input revision, atomic publication of all neighbors and consumers, eviction on the return trip, or equivalence of every final view to a clean rebuild. The benchmark checks phase lengths and timing coverage. It does not independently verify every editor command's effect.
