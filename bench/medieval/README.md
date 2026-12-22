# Medieval kit benchmarks

See the [terrain edit workloads and measurements](TERRAIN.md), [incremental PCG results](INCREMENTAL.md) and the [earlier 4K bottleneck analysis](RESULTS.md).

From the Box repository root, use the release build with the GPU backend and timestamp queries. Run one workload at a time. The three commands below use the same offscreen 3840 × 2160 surface and disable pacing.

```sh
bake3 run bench/medieval --cfg release --local-env -- --headless etc/scenes/pcg-medieval/run-geometry.flecs
bake3 run bench/medieval --cfg release --local-env -- --headless etc/scenes/pcg-medieval/run-interactions.flecs
bake3 run bench/medieval --cfg release --local-env -- --headless etc/scenes/pcg-medieval/run-plots.flecs
```

Exit code 2 means at least one measured frame exceeded 8.3 ms. Exit code 0 requires complete measurements within budget. Missing GPU timestamps, a missing workload, the wrong resolution or application errors invalidate a run. Use the executable directly to obtain the original exit code if the build tool maps failures to its own status.

## Scenes

The [kit](../../etc/scenes/pcg-medieval/README.md) opens each `bench-*.flecs` file in the standard editor. Each `run-*.flecs` file includes its scene and the shared [workload](../../etc/scenes/pcg-medieval/cfg/workload.flecs). For a longer steady-state sample, run Box's built-in benchmark against a scene, for example

```sh
bake3 run apps/boxrun --cfg release --local-env -- --benchmark --headless --fail-on-error etc/scenes/pcg-medieval/bench-geometry.flecs
```

| Scene | Workload |
| --- | --- |
| Geometry | An 8 × 12 town of gabled houses and round towers with openings, galleries and roof details |
| Interactions | 12 roads and 11 dividers crossing 10 canals, ramparts and fences, exercising placement, clearance and contact rules |
| Plots | 20 each of forest, farm, flower and vegetation plots, with five subtractive strips |

## Measurement

Each run warms up for 600 frames, then measures 980 frames. It keeps the kit's effects, shadows, wind, camera-dependent settings and editor. The camera looks at the origin from a distance of 65 units. The first use of a pipeline during a measured phase counts toward the budget.

| Phase | Frames | Action |
| --- | ---: | --- |
| Steady | 180 | Hold orthographic height at 48 |
| Near | 180 | Orbit 360 degrees at height 12 |
| Far | 180 | Orbit 360 degrees at height 108 |
| Zoom | 184 | Move from 108 to 12 and back, then return to 48 for four frames |
| Place | 32 | Create a house eight times, allowing four frames per placement |
| Move | 96 | Drag each house 12 times along X |
| Resize | 96 | Expand and shrink each house in 12 steps |
| Delete | 32 | Remove each house and measure four frames including follow-up work |

The edit phases are interleaved. Place and delete means include the follow-up frames. Inspect the maximum for individual stalls. The same house tool is used across scenes so the surrounding scene is the variable.

Wall time is the interval between frames. The main and render columns sample CPU work from Box's load panel. GPU busy time and pass labels come from timestamp queries matched to the frame that produced the render packet. The runner drains 32 frames after the last edit. The threads and GPU overlap and may be working on different packets. Their times should not be added. The runner prints one row per timeline. Set `BOX_TERRAIN_TRACE` to a CSV path to keep per-packet counters and GPU pass times.

The kit uses `Impostor.view_height` to select detail per view. Zero preserves distance-based behavior. At an orthographic height below the threshold, full meshes stay visible and cards are culled. At or above the threshold the configured distance and fade apply. Perspective views convert the height to a distance using the vertical field of view and preserve the fade as a fraction of that distance.
