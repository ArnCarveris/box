# Medieval 4K frame times

**The 8.3 ms maximum remains unmet in all three scenes.** Every phase missed at least one frame on minime. The largest gain came from geometry edits. On the M6, time per move fell by 92% for geometry, 85% for interactions and 37% for plots. Across the three scenes, 2,489 of 2,940 frames still exceeded budget on that machine. The M4 Max's steady and camera timings varied substantially across runs.

| M6 scene | Initial steady → final | Initial move → final | Initial resize → final | Final worst interval |
| --- | ---: | ---: | ---: | ---: |
| Geometry | 19.11 → 18.86 | 465.00 → 35.60 | 458.10 → 35.62 | 61.63 on placement |
| Interactions | 17.37 → 17.32 | 128.94 → 19.49 | 127.08 → 19.50 | 54.57 on zoom |
| Plots | 26.01 → 15.89 | 28.64 → 18.17 | 28.64 → 18.21 | 49.47 on near orbit |

## Method

Measurements on December 17, 2026 used the [release runner and scripted editor workload](README.md) at 3840 × 2160 with Metal on macOS 15.7.4 (M4 Max) and 27.0 (M6), compiled with `-O3 -flto=thin -DNDEBUG`. Each full run includes 600 warmup frames, 980 measured frames and a timestamp drain. The budget applies to every measured interval. No camera transitions or first-use stalls were excluded. The default headless path waits for pending pipelines and terrain feedback, which can increase frame intervals relative to a window. These measurements exclude display pacing and input device latency.

Times are in milliseconds. Main CPU, render CPU, GPU busy time and wall interval are separate means. The stages overlap. The last columns give wall percentiles, worst interval, misses over total frames and mean GPU pass costs. DoF means depth of field. Placement and deletion each include three follow-up frames per operation. The maximum helps distinguish a costly first frame from the following frames.

The initial M4 Max geometry measurement precedes all optimizations. Interactions and plots already included the first cut-dependency change. The early script counted 180 zoom frames. The final version adds four frames at the starting height before placing anything. The initial wall column reports mean frame interval before the changes. Use the individual comparisons below for attribution. Runs included the existing local worktree changes. The M6 baseline used the original engine and shaders with the final script including all 184 zoom frames. Both machines ran the same final release binary and scene assets. The [data file](results.csv) includes a second M4 Max run, peak CPU and GPU timings where available and separate asynchronous loading tests.

## Remaining bottlenecks

| Scene | Steady | Editing | Static scene with moving camera |
| --- | --- | --- | --- |
| Geometry | Forward shading and depth prepass dominate. On the M6 those passes alone cost 11.91 ms. | Main-thread PCG resolution still revisits sockets, claims and generated outputs across the scene. Cut collection still builds and sorts records. Placement and deletion pay for hierarchy and output changes. Dragging and resizing repeat the solve on successive frames. | Near views spend nearly as much GPU time on DoF as on forward rendering. Far views spend most time on forward and depth. Zoom brings back the higher shading cost. The local render thread also stalls on first use. |
| Interactions | Forward shading alone takes 8.69 ms on the M6. DoF and SMAA add 3.81 ms. | Clearance formerly measured the same paths repeatedly. Remaining CPU work includes evaluating area edges, paths, scatter relations and updating the model. Placement peaks at 22 ms on the M6 main thread. Dragging and resizing still exceed budget there. The GPU limits sustained throughput. | Forward shading and DoF lead nearby. Terrain page updates and feedback add spikes during zoom. Even with far GPU time averaging 7.06 ms the mean interval exceeds budget. |
| Plots | Stable cache residency removed continuous terrain rebakes. Vegetation shading, DoF and prepass lead. | Moving and resizing average under 5 ms on the M6 main thread. Creation and deletion still exceed 13 ms at peak. Rendering dominates the intervals across all four operations. | Near foliage is expensive to shade and shadow. Forward alone averages 10.18 ms on the M6. Far views benefit from cards but still spike during the transition. Zoom no longer rebuilds the entire population on the CPU. GPU work still peaks above 45 ms. |

CPU attribution comes from macOS sampling during edits and camera transitions. Initially the cut update accounted for about four fifths of sampled geometry work, especially sorting repeated ancestor entries and scanning descendants. Repeated nearest-shape evaluation dominated the initial interaction profile. GPU pass timings come from timestamp queries. A long render-thread interval can include a pipeline wait. The pass timings alone cannot attribute each stall to a specific compiler operation.

## Individual comparisons

Each row uses the same machine and metric on both sides. The shorter edit comparisons used two edit cycles after warmup. A pass or thread improvement can be much larger than its effect on the wall interval. Values preceded by ≤ are bounds from the third-largest reported pass, since the affected pass left the top three.

| Commit | Machine | Workload and metric | Before | After |
| --- | --- | --- | ---: | ---: |
| dbd0938f5 | M4 Max | Geometry move, wall, deduplicated cut dependencies | 591.64 | 194.38 |
| 80a271165 | M6 | Geometry move, render CPU, coalesced buffer uploads | 105.73 | 7.89 |
| 159f46cc3 | M6 | Interactions move, wall, reused clearance measurements | 107.67 | 24.54 |
| cec2b5c16 | M4 Max | Plots steady, wall, stabilized terrain residency | 16.28 | 10.61 |
| efd22dffa | M4 Max | Geometry move, wall, shared hierarchy scans | 151.33 | 91.53 |
| 4bfbb54f6 | M4 Max | Geometry move, wall, indexed claim conflicts | 126.96 | 91.53 |
| 95571aca8 | M4 Max | Geometry move, wall, stable cut headers | 91.53 | 52.15 |
| 68e3d699e | M4 Max | Interactions move, GPU outline mask reduction | 1.48 | ≤0.67 |
| a97beb224 | M6 | Interactions move, main CPU, bounded path queries | 13.07 | 10.35 |
| fb73b221d | M4 Max | Plots zoom, wall, per-view impostor selection | 10.03 | 8.43 |
| 87f64f36a | M6 | Plots near, GPU shadow atlas, cached full-detail shadows | 4.48 | ≤2.68 |
| 32a74bde5 | M6 | Geometry move, wall, retained cut hierarchies | 41.38 | 34.77 |
| 02717b03f | M6 | Plots steady, GPU DoF, fused composite | 2.90 | 2.57 |

The two comparisons ending at 91.53 ms were separate ablations of the same combined build. The improvements cannot be added. Per-view impostors reduced peak main CPU during zoom on the M6 from 49.41 to 0.40 ms. They also increased near-view GPU time from 19.86 to 22.87 ms before the shadow cache change. The final near-view GPU mean was 20.24 ms. Commit 36d870b18 also corrected extraction and accounting of cards outside all active views.

## Run variability

A repeat on the M4 Max reduced the steady geometry GPU mean from 21.56 to 17.20 ms. The near-orbit render-thread peak remained at 259.08 ms after reaching 306.58 ms in the first run. Background media analysis and indexing were active during local runs. No external processes were stopped. Initial and final GPU times on this machine are too variable to isolate a regression from those measurements alone.

In two additional M6 runs with `--async-loads`, the interaction zoom peak fell from 54.57 to 19.39 ms and the far mean from 9.42 to 6.63 ms. The plots zoom peak remained high at 46.09 ms. This option changes loading and terrain scheduling, so these diagnostic results are excluded from the primary comparison.

The M6 baseline and final runs show that some phases changed little or regressed. For example, the interaction far-orbit average rose from 9.17 to 9.42 ms. Timing differences of this size need repeated measurements before attributing them to a code change. Large initial spikes during first use also depend on the state of the system shader cache. Neither machine had its system cache cleared.

The largest remaining CPU opportunity is to update only affected PCG outputs and their dependents, preserving deterministic ordering for claims and socket choices. On the GPU, the M6 needs lower forward and prepass costs even before allowing time for post-processing. The close foliage view and the interaction scene each exceed the budget in forward rendering alone. Reducing first-use pipeline stalls and scheduling terrain uploads across frames are separate requirements for meeting a maximum across camera transitions.

## Apple M4 Max

### Geometry on the M4 Max

907 of 980 frames exceeded 8.3 ms.

| Phase | Initial wall | Main | Render | GPU | Wall | p99 | Max | Misses | Largest GPU passes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Steady | 12.56 | 0.71 | 1.75 | 21.56 | 21.63 | 23.16 | 23.75 | 180/180 | forward 10.84 prepass 4.65 DoF 2.04 |
| Near | 10.80 | 0.79 | 6.59 | 10.33 | 14.53 | 295.03 | 306.58 | 123/180 | forward 3.26 DoF 2.57 prepass 1.21 |
| Far | 7.53 | 0.75 | 3.43 | 10.91 | 11.64 | 29.44 | 139.26 | 179/180 | forward 6.30 prepass 3.10 shadow atlas 0.66 |
| Zoom | 9.48 | 0.74 | 2.41 | 16.67 | 16.54 | 29.85 | 29.87 | 184/184 | forward 7.98 prepass 3.46 shadow cache 1.53 |
| Place | 337.37 | 36.28 | 15.92 | 15.62 | 46.76 | 205.70 | 205.70 | 25/32 | forward 7.10 prepass 3.56 DoF 1.34 |
| Move | 598.66 | 44.04 | 4.40 | 15.33 | 44.06 | 51.24 | 51.24 | 96/96 | forward 7.04 prepass 3.10 DoF 1.34 |
| Resize | 624.14 | 44.00 | 4.29 | 15.11 | 44.02 | 49.37 | 49.37 | 96/96 | forward 6.92 prepass 3.03 DoF 1.33 |
| Delete | 314.32 | 33.73 | 3.17 | 14.51 | 33.75 | 71.24 | 71.24 | 24/32 | forward 6.93 prepass 3.43 DoF 1.31 |

### Interactions on the M4 Max

915 of 980 frames exceeded 8.3 ms.

| Phase | Initial wall | Main | Render | GPU | Wall | p99 | Max | Misses | Largest GPU passes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Steady | 11.19 | 0.26 | 1.05 | 14.70 | 16.72 | 18.11 | 18.18 | 180/180 | forward 9.25 DoF 1.87 SMAA 0.96 |
| Near | 14.29 | 0.32 | 2.96 | 8.72 | 12.89 | 36.45 | 236.37 | 180/180 | forward 3.23 DoF 1.90 SMAA 0.93 |
| Far | 8.41 | 0.24 | 2.06 | 6.36 | 9.79 | 19.50 | 148.73 | 152/180 | forward 4.53 terrain cache 0.44 prepass 0.39 |
| Zoom | 10.24 | 0.26 | 1.20 | 11.73 | 13.95 | 39.45 | 47.42 | 149/184 | forward 6.72 terrain cache 1.07 DoF 1.05 |
| Place | 117.27 | 8.96 | 12.94 | 15.84 | 29.53 | 376.23 | 376.23 | 30/32 | forward 9.07 DoF 1.76 prepass 0.99 |
| Move | 160.13 | 14.65 | 1.84 | 15.65 | 18.28 | 22.68 | 22.68 | 96/96 | forward 8.82 DoF 1.77 SMAA 0.95 |
| Resize | 158.92 | 15.66 | 1.95 | 15.95 | 18.76 | 21.97 | 21.97 | 96/96 | forward 8.98 DoF 1.82 SMAA 0.95 |
| Delete | 76.68 | 6.57 | 1.68 | 14.70 | 18.36 | 24.34 | 24.34 | 32/32 | forward 9.10 DoF 1.86 SMAA 0.97 |

### Plots on the M4 Max

731 of 980 frames exceeded 8.3 ms.

| Phase | Initial wall | Main | Render | GPU | Wall | p99 | Max | Misses | Largest GPU passes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Steady | 15.98 | 0.25 | 1.19 | 11.97 | 14.35 | 15.63 | 15.90 | 180/180 | forward 4.25 prepass 2.32 DoF 1.85 |
| Near | 15.28 | 0.33 | 1.51 | 18.11 | 20.59 | 36.29 | 53.98 | 180/180 | forward 9.99 prepass 2.43 DoF 2.00 |
| Far | 6.19 | 0.21 | 1.44 | 2.72 | 5.52 | 19.86 | 20.80 | 17/180 | forward 1.12 prepass 0.55 shadow atlas 0.20 |
| Zoom | 10.41 | 0.22 | 1.31 | 8.56 | 10.82 | 32.11 | 43.57 | 99/184 | forward 3.41 prepass 1.53 DoF 0.87 |
| Place | 27.20 | 5.47 | 13.11 | 12.45 | 26.41 | 374.44 | 374.44 | 31/32 | forward 4.05 prepass 2.28 DoF 1.74 |
| Move | 18.11 | 5.49 | 2.00 | 12.18 | 15.06 | 17.43 | 17.43 | 96/96 | forward 4.01 prepass 2.10 DoF 1.73 |
| Resize | 18.05 | 6.42 | 2.08 | 12.37 | 15.23 | 17.62 | 17.62 | 96/96 | forward 4.07 prepass 2.14 DoF 1.77 |
| Delete | 17.23 | 4.56 | 1.78 | 11.55 | 14.96 | 17.05 | 17.05 | 32/32 | forward 4.12 prepass 2.18 DoF 1.78 |

The M4 Max missed the budget on 2,553 of 2,940 measured frames.

## Apple M6

### Geometry on the M6

822 of 980 frames exceeded 8.3 ms.

| Phase | Initial wall | Main | Render | GPU | Wall | p99 | Max | Misses | Largest GPU passes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Steady | 19.11 | 0.56 | 1.47 | 18.84 | 18.86 | 19.81 | 19.84 | 180/180 | forward 8.06 prepass 3.85 DoF 2.49 |
| Near | 12.65 | 0.58 | 1.94 | 11.44 | 11.61 | 18.76 | 19.53 | 180/180 | forward 3.48 DoF 3.22 prepass 1.53 |
| Far | 8.31 | 0.51 | 2.13 | 8.24 | 8.32 | 12.83 | 15.23 | 42/180 | forward 4.36 prepass 2.49 shadow atlas 0.51 |
| Zoom | 13.63 | 0.51 | 1.92 | 13.76 | 13.54 | 23.36 | 23.44 | 180/184 | forward 5.85 prepass 2.89 DoF 1.36 |
| Place | 262.62 | 29.76 | 3.11 | 20.22 | 29.78 | 61.63 | 61.63 | 24/32 | forward 8.17 prepass 3.95 DoF 2.54 |
| Move | 465.00 | 35.59 | 3.55 | 20.33 | 35.60 | 40.46 | 40.46 | 96/96 | forward 8.14 prepass 3.92 DoF 2.52 |
| Resize | 458.10 | 35.60 | 3.43 | 20.31 | 35.62 | 42.33 | 42.33 | 96/96 | forward 8.12 prepass 3.90 DoF 2.52 |
| Delete | 240.11 | 27.11 | 2.56 | 19.16 | 27.13 | 52.51 | 52.51 | 24/32 | forward 8.10 prepass 3.86 DoF 2.53 |

### Interactions on the M6

930 of 980 frames exceeded 8.3 ms.

| Phase | Initial wall | Main | Render | GPU | Wall | p99 | Max | Misses | Largest GPU passes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Steady | 17.37 | 0.21 | 0.70 | 15.66 | 17.32 | 17.67 | 17.69 | 180/180 | forward 8.69 DoF 2.44 SMAA 1.37 |
| Near | 17.39 | 0.26 | 1.34 | 12.14 | 14.49 | 27.29 | 40.56 | 180/180 | forward 4.21 DoF 2.94 SMAA 1.53 |
| Far | 9.17 | 0.25 | 1.16 | 7.06 | 9.42 | 17.98 | 23.21 | 179/180 | forward 4.48 prepass 0.70 terrain cache 0.64 |
| Zoom | 15.38 | 0.23 | 0.95 | 12.34 | 14.24 | 48.00 | 54.57 | 135/184 | forward 6.08 terrain cache 1.33 DoF 1.28 |
| Place | 89.51 | 6.56 | 1.39 | 16.97 | 18.86 | 34.47 | 34.47 | 32/32 | forward 8.78 DoF 2.45 SMAA 1.44 |
| Move | 128.94 | 10.36 | 1.35 | 17.12 | 19.49 | 19.96 | 19.96 | 96/96 | forward 8.81 DoF 2.45 SMAA 1.44 |
| Resize | 127.08 | 10.69 | 1.37 | 17.10 | 19.50 | 20.25 | 20.25 | 96/96 | forward 8.79 DoF 2.45 SMAA 1.44 |
| Delete | 58.92 | 4.58 | 1.18 | 15.93 | 18.92 | 19.90 | 19.90 | 32/32 | forward 8.74 DoF 2.45 SMAA 1.44 |

### Plots on the M6

737 of 980 frames exceeded 8.3 ms.

| Phase | Initial wall | Main | Render | GPU | Wall | p99 | Max | Misses | Largest GPU passes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Steady | 26.01 | 0.17 | 0.78 | 14.53 | 15.89 | 17.30 | 17.30 | 180/180 | forward 4.87 DoF 2.57 prepass 2.33 |
| Near | 23.35 | 0.22 | 1.09 | 20.24 | 22.15 | 31.44 | 49.47 | 180/180 | forward 10.18 DoF 3.06 prepass 2.66 |
| Far | 11.04 | 0.21 | 1.17 | 4.04 | 6.56 | 22.04 | 22.23 | 16/180 | forward 1.59 prepass 0.75 shadow atlas 0.36 |
| Zoom | 14.80 | 0.21 | 1.18 | 10.94 | 12.85 | 44.59 | 48.32 | 105/184 | forward 4.05 prepass 1.57 DoF 1.34 |
| Place | 38.57 | 4.22 | 1.59 | 15.57 | 17.65 | 27.50 | 27.50 | 32/32 | forward 4.90 DoF 2.58 prepass 2.36 |
| Move | 28.64 | 4.38 | 1.51 | 15.65 | 18.17 | 18.68 | 18.68 | 96/96 | forward 4.91 DoF 2.58 prepass 2.38 |
| Resize | 28.64 | 4.93 | 1.54 | 15.65 | 18.21 | 19.83 | 19.83 | 96/96 | forward 4.90 DoF 2.58 prepass 2.38 |
| Delete | 27.76 | 3.53 | 1.33 | 14.62 | 17.47 | 18.95 | 18.95 | 32/32 | forward 4.88 DoF 2.57 prepass 2.34 |

The M6 missed the budget on 2,489 of 2,940 measured frames.
