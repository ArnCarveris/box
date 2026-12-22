# Incremental PCG at 4K

The geometry workload's main thread spent 45.3% less time per move. The mean frame interval fell from 34.75 to 20.59 ms. GPU work alone averaged 20.46 ms during those moves. **Every phase still had frames above 8.3 ms**, with 2,481 misses across 2,940 frames.

Interaction moves used 16.9% less main-thread time, with a 0.08 ms increase in mean frame interval. Plot moves cost 0.19 ms more on the main thread and 0.07 ms more per frame. Neither workload gained frame throughput. The geometry workload still exceeds the budget on both CPU and GPU while editing. Forward rendering and the depth prepass alone average 12.15 ms during geometry moves.

## What an edit updates

The model tracks edited entities, their descendants and the producers of generated output. It retains the previous footprints of moved and deleted targets. Constraints that touch either the old or the new footprint can become active. Contact pairs also track the opposite endpoint. Ground and water samples identify owners that need another solve when the sampled values change.

Claims reuse their decisions in priority order. A changed decision propagates to overlapping candidates in the same group. The occupied bounds tree persists across edits. Merges replay against the pre-merge dimensions to prevent accumulated growth. Socket rules preserve ordinal choices and links retain eligible pairs. Matching replays in distance order so a freed endpoint can change a later pairing. Outputs that lose their producer or their eligibility are removed.

There is still work proportional to scene size. The solver enumerates inputs and output metadata, visits candidate lists, sorts claims and replays link selection. It checks aggregate mesh bounds for targets without explicit footprints. Initial load and edits to scripts, template inheritance and shared contact, socket or link rules can require a full solve. These measurements cover object edits with the existing rules.

## Comparison

On December 17, 2026, minime.local ran the [same scripted workloads](README.md) on an Apple M6 with Metal and macOS 27.0. The release build used `-O3 -flto=thin -DNDEBUG`. Each run used an unpaced 3840 × 2160 offscreen surface, 600 warmup frames and 980 measured frames. The baseline is `1da011576` and the final build is `9550ed119`. These are fresh runs following the [earlier optimizations](RESULTS.md).

A separate Flecs test job ran on minime during the first final build measurement. The table uses a repeat of all three scenes with the same executable after that job ended. The [timing data](incremental.csv) includes both runs, the baseline and intermediate samples. The busy run averaged 29.74 ms of main-thread work per geometry move. No other jobs were stopped.

The table tracks mean main-thread CPU time per frame in milliseconds for geometry authoring. Each row uses a separate build. The reduction column compares move time with the preceding row.

| Change | Commit | Move | Resize | Move reduction |
| --- | --- | ---: | ---: | ---: |
| Baseline | `1da011576` | 34.74 | 34.24 | — |
| Track changed hierarchies and reconcile outputs | `47fb55d53` | 29.33 | 29.25 | 15.6% |
| Propagate claim decisions | `b5ddddb6a` | 23.55 | 23.54 | 19.7% |
| Invalidate constraints at old and new bounds | `4a4edf4ee` | 23.97 | 23.78 | -1.8% |
| Reuse socket pairs and link tests | `88d6b70c9` | 19.82 | 20.02 | 17.3% |
| Refit the occupied bounds tree | `7373ed11a` | 19.26 | 19.29 | 2.8% |
| Follow hierarchy and tag changes and share target shapes | `4d534756d` | 18.36 | 18.66 | 4.7% |
| Include water, mesh and visibility dependencies | `9550ed119` | 18.99 | 19.20 | -3.4% |

## Frame measurements

Times are in milliseconds. Main CPU and frame interval show baseline → final means. Render CPU and GPU are final means. These stages overlap. The last columns report the final 99th percentile and maximum frame interval, the number of frames over budget and the two most expensive GPU passes. Placement and deletion include three follow-up frames per operation. The baseline includes first-use stalls, including a 157.65 ms geometry placement frame and a 186.80 ms near orbit frame in interactions. Changes to those peaks cannot be attributed to PCG alone.

### Geometry

| Phase | Main CPU | Render CPU | GPU | Frame interval | p99 | Maximum | Misses | Leading GPU passes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| steady | 0.55 → 0.58 | 1.50 | 18.84 | 18.83 → 18.87 | 19.88 | 20.29 | 180/180 | forward 8.06 · prepass 3.85 |
| near | 0.58 → 0.59 | 1.95 | 11.44 | 13.49 → 11.61 | 18.86 | 19.48 | 180/180 | forward 3.48 · DoF 3.22 |
| far | 0.50 → 0.49 | 2.12 | 8.23 | 8.76 → 8.31 | 12.88 | 15.45 | 37/180 | forward 4.36 · prepass 2.47 |
| zoom | 0.53 → 0.51 | 1.94 | 13.76 | 13.52 → 13.53 | 23.50 | 23.58 | 179/184 | forward 5.85 · prepass 2.89 |
| place | 28.23 → 16.14 | 3.29 | 20.29 | 36.20 → 19.54 | 43.74 | 43.74 | 23/32 | forward 8.19 · prepass 3.99 |
| move | 34.74 → 18.99 | 3.53 | 20.46 | 34.75 → 20.59 | 22.90 | 22.90 | 96/96 | forward 8.14 · prepass 4.01 |
| resize | 34.24 → 19.20 | 3.53 | 20.46 | 34.25 → 20.58 | 23.08 | 23.08 | 96/96 | forward 8.13 · prepass 4.00 |
| delete | 26.46 → 14.98 | 3.22 | 19.26 | 26.47 → 20.43 | 41.28 | 41.28 | 27/32 | forward 8.10 · prepass 3.91 |

### Interactions

| Phase | Main CPU | Render CPU | GPU | Frame interval | p99 | Maximum | Misses | Leading GPU passes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| steady | 0.22 → 0.22 | 0.73 | 15.68 | 17.31 → 17.34 | 17.69 | 17.71 | 180/180 | forward 8.70 · DoF 2.44 |
| near | 0.25 → 0.26 | 1.35 | 12.16 | 15.47 → 14.53 | 27.24 | 40.61 | 180/180 | forward 4.23 · DoF 2.94 |
| far | 0.22 → 0.22 | 1.08 | 7.06 | 9.31 → 9.33 | 18.16 | 23.11 | 180/180 | forward 4.48 · prepass 0.69 |
| zoom | 0.24 → 0.22 | 0.93 | 12.33 | 14.34 → 14.23 | 47.95 | 54.46 | 129/184 | forward 6.07 · terrain_cache 1.32 |
| place | 6.44 → 4.85 | 1.39 | 17.01 | 18.82 → 18.88 | 34.49 | 34.49 | 32/32 | forward 8.80 · DoF 2.45 |
| move | 10.19 → 8.47 | 1.38 | 17.15 | 19.45 → 19.53 | 20.27 | 20.27 | 96/96 | forward 8.82 · DoF 2.45 |
| resize | 10.70 → 8.76 | 1.39 | 17.15 | 19.47 → 19.52 | 20.38 | 20.38 | 96/96 | forward 8.81 · DoF 2.45 |
| delete | 4.51 → 3.44 | 1.14 | 15.95 | 18.95 → 18.88 | 19.90 | 19.90 | 32/32 | forward 8.75 · DoF 2.45 |

### Plots

| Phase | Main CPU | Render CPU | GPU | Frame interval | p99 | Maximum | Misses | Leading GPU passes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| steady | 0.17 → 0.18 | 0.79 | 14.54 | 15.88 → 15.90 | 16.35 | 17.15 | 180/180 | forward 4.88 · DoF 2.57 |
| near | 0.22 → 0.23 | 1.10 | 20.24 | 22.05 → 22.18 | 29.92 | 49.51 | 180/180 | forward 10.18 · DoF 3.06 |
| far | 0.20 → 0.20 | 1.11 | 4.03 | 6.53 → 6.49 | 21.49 | 22.23 | 15/180 | forward 1.59 · prepass 0.74 |
| zoom | 0.21 → 0.20 | 1.09 | 10.93 | 12.79 → 12.72 | 44.89 | 48.31 | 107/184 | forward 4.05 · prepass 1.63 |
| place | 4.23 → 4.42 | 1.64 | 15.58 | 17.63 → 17.70 | 27.38 | 27.38 | 32/32 | forward 4.91 · DoF 2.58 |
| move | 4.28 → 4.47 | 1.53 | 15.66 | 18.12 → 18.19 | 19.25 | 19.25 | 96/96 | forward 4.91 · DoF 2.58 |
| resize | 4.93 → 5.03 | 1.55 | 15.65 | 18.18 → 18.21 | 19.79 | 19.79 | 96/96 | forward 4.91 · DoF 2.58 |
| delete | 3.46 → 3.64 | 1.36 | 14.64 | 17.51 → 17.50 | 19.04 | 19.04 | 32/32 | forward 4.88 · DoF 2.58 |

## Correctness checks

The [scene tests](../../test/cpu/scene/src/Pcg.c) include eight new cases. One compares occupancy after each of 96 edits across 48 claims with a forced full solve. Other cases exercise retained outputs, cascading claim changes, merges, link pairing, reparenting, target tags, water and nested visibility. All eight passed.

The full CPU scene suite had 250 passes and one failure. `Pcg.runs_and_links` failed the same midpoint sag assertion in a separate build of `1da011576`.
