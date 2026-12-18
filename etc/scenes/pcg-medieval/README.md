# Medieval PCG scenes

From the Box repository root, run

```sh
bake3 --local-env
bake3 run apps/boxrun --local-env -- etc/scenes/pcg-medieval/full-scene.flecs
```

See the [4K benchmark runner](../../../bench/medieval/README.md) for automated camera and editor workloads.

Replace the filename with any scene below. The studies below open in the same editor. Press **H** to show or hide the controls.

| Scene | Source |
| --- | --- |
| [Geometry benchmark](bench-geometry.flecs) | 96 detailed houses and towers |
| [Interaction benchmark](bench-interactions.flecs) | 230 intersections of roads, fences, ramparts and canals |
| [Plot benchmark](bench-plots.flecs) | 80 overlapping plots and five clearings |
| [Full scene](full-scene.flecs) | Threewaters, a fortified market town with eight river crossings |
| [Planting garden](planting-garden.flecs) | Two overlapping woods, a heather heath, a flower border and a kitchen garden along a brook and footpath |
| [River example](river-example.flecs) | An isolated path with a terrain modifier and water layer |
| [Brookvale](brookvale.flecs) | Brookvale, the 47 objects from the demo's sampleScene plus its surrounding vegetation |
| [Courtyard](courtyard.flecs) | Reconstructed study |
| [Building joints](building-joints.flecs) | Reconstructed study |
| [Castle frontage](castle-frontage.flecs) | Reconstructed study |
| [Autumn square](autumn-square.flecs) | Reconstructed study |
| [Waterside house](waterside-house.flecs) | Reconstructed study |
| [Three lookouts](three-lookouts.flecs) | Reconstructed study |
| [Market lane](market-lane.flecs) | Reconstructed study |
| [Hanging turret](hanging-turret.flecs) | Reconstructed study |
| [Rivers and ramparts](rivers-and-ramparts.flecs) | Reconstructed study |
| [Harvest square](harvest-square.flecs) | Reference 1, autumn town |
| [Lily cottage](lily-cottage.flecs) | Reference 2, waterside balcony |
| [Bell garden](bell-garden.flecs) | Reference 3, open galleries and flared roofs |
| [Briar hill](briar-hill.flecs) | Reference 4, hanging turret and sagging ridge |

## Threewaters

The full scene covers 64 × 44 m, twice Brookvale’s area. The keep overlooks a market street between the two main bridges. Follow the river west to a ford through a low wall or east to a bridge under a single arch shared by the road and river. The south garden has a closed fence with three road openings.

Road 11 uses cool grey granite setts and road 10 uses warmer sandstone. Each crosses the water on a matching stone arch with a paved deck, coping stones and capped end piers. Earth paths get a timber bridge when the channel is wider than 2.15 m or the road is wider than 1.55 m at the crossing. Smaller earth crossings get stepping stones. The table lists site IDs for editing each combination.

| Road | Channel | Where to look |
| --- | --- | --- |
| Narrow | Narrow | West ford (13 × 1) and south brook (15 × 3) |
| Wide | Narrow | East water gate (14 × 1) and market street (10 × 2) |
| Narrow | Wide | East market bridge (12 × 1) and mill drain (20 × 1) |
| Wide | Wide | Main approach to the keep (11 × 1) |

Walls 30 and 33 cross both streets and waterways at different heights. Wall 34 spans the east bridge and wall 35 leaves the ford open. The lower walls 32 and 40 break at the banks. Portals 50–53 attach to road openings and follow them as the streets move.

## The Marches

[The Marches](marches.flecs) is a 1 km × 1 km performance scene with 1,024 courtyard blocks and 12,288 buildings. Each 31.25 m square block has 12 buildings, with their footprints covering about 49% of the map. It uses the camera controller without the editing UI. The scene runs at 60 FPS by default.

```sh
bake3 run apps/boxrun --local-env --cfg release -- etc/scenes/pcg-medieval/marches.flecs --camera lane
```

Press **1** for first-person walking, **2** for perspective flight, or **3** for orthographic flight. Walking and flight remember separate positions and viewing directions. Switching between the two flight projections keeps the camera in place.

Use **WASD** to move and hold the right mouse button to look around. Hold **Shift** to move faster. While walking, press **Space** to jump or hold **Ctrl** to crouch. In flight, use **Q** and **E** to descend and ascend.

Use `camera` for a close diorama, `district` for a neighborhood, `county` for the full city, and `lane` or `gate` for street level. The `rooftops` perspective looks diagonally across the city from 24 m up. To measure 600 settled frames per view at 3840 × 2160 with the cap removed, run

```sh
for cam in camera district county lane gate rooftops; do
  bake3 run apps/boxrun --local-env --cfg release -- --headless --benchmark etc/scenes/pcg-medieval/marches.flecs --camera "$cam"
done
```

The Marches repeats 16 block designs. Each block contains instances of the kit's building templates. The `Skyline` template uses a shared shell and roof for distant buildings. The street and close views use the detailed `Gable` template in nearby blocks. As the camera moves, the detailed blocks follow its position and viewing direction.

## Editor benchmarks

[Empty board](bench-empty.flecs) sets the land width to 128 m and zooms out to the maximum orthographic height of 110 m. [Single river](bench-river.flecs) adds a 25 m diagonal channel on a board of the same size, viewed from above. [Forest zoom](bench-forest.flecs) repeatedly zooms between 6 and 22 m over a 39 × 29 m forest. This crosses both vegetation detail thresholds with tilt shift off.

Run each release benchmark for 600 measured frames at 3840 × 2160. Check the **Frame** row for the 99th percentile and maximum in milliseconds. The empty board and single river targets are under 8.3 ms per frame. The interactive editor caps the frame rate at 60 FPS.

```sh
for scene in bench-empty bench-river bench-forest; do
  bake3 run apps/boxrun --local-env --cfg release -- --headless --benchmark "etc/scenes/pcg-medieval/$scene.flecs"
done
```

Flat tiles use a smaller grid while the river channel keeps its detailed grid. The editor sets `Grass.field_pixels` to 15. As the tallest blades shrink from 27 to 15 pixels, the terrain shader gradually takes over drawing the grass. Setting the threshold to zero disables this transition.

The river test checks that idle frames, panning and zooming reuse the cached heights. It changes the strength of the cut and checks that the terrain updates and then settles again.

```sh
BOX_HEADLESS_ONLY=1 bake3 run test/gpu/render --local-env -- TerrainModifier.river_uses_cached_heights
```

## Editing

- Click **Clear scene** in the history section to remove all editable objects and their attachments. The base terrain and lighting stay in place. Click **Undo** to restore everything in one step.
- Open **World** on the top toolbar to change the time of day, season and terrain size. The time slider displays local solar time. Terrain size preserves the board’s aspect ratio and accommodates its placed objects.
- Select an object to open the floating inspector. Click empty ground or press Escape to dismiss it. On smaller screens, scroll the build menu and inspector to reach the remaining controls.
- In the building inspector, **Footprint** controls width, depth, height, elevation, rotation and round walls. **Roof** sets the form, rise, sag and flare. **Material** pairs a wall finish with a palette. Wood, plaster, ashlar, rubble and brick continue up the gable ends. **Decorations** has separate switches for **Shutters**, **Planters** and exterior **Props**. **Gallery** appears on buildings with hip or conical roofs. Select any bay window, including the one in a gable end, to override its settings.
- Drag a chimney to any of the four edges of a rectangular roof to extend the stack down the outside wall.
- Draw a path or river through a house to cut arched openings where it enters and leaves. End a path at the wall to create a door. Run a river alongside a house to place a millwheel where the paddles can reach the water.
- Place a forest, vegetation, farm or flower plot, then set its width, depth, rotation, density and oval or rectangular footprint. Plots can extend past the map edges. **Edge falloff (m)** is the distance inside the perimeter over which planting thins. Zero keeps density uniform to the edge. Overlapping plots each contribute plants.
- Choose **Subtract** and place the red outline over a clearing. **Clear from plots** chooses the source plots and **Species to remove** chooses the plants. Both lists start fully checked. Uncheck anything you want to preserve. Click the cleared ground to select the outline again. Moving or deleting the outline restores the original planting. The soil stays in place.
- Use the **Species** checkboxes to choose which assets a plot can grow. Click **Mix** to cycle among three plant communities for each plot type. **New planting pattern** changes the seed. Forests combine trees with holly, hazel, bracken, fallen logs, stumps and fungi. Heath, flowering scrub and prairie have different proportions of heather, flowering broom, sage and seed heads. Foxgloves grow where woods meet open vegetation or flowers. Crop rows thin in shade, and heavy woodland growth gives way at cultivated plots. **Row spacing** and the plot rotation control the farm layout.
- Pick a tool on the left to preview the object and its interactions at the pointer. Click to place it. For paths, rivers, walls and fences, drag to shape the spline and release to place it. Hold Shift to draw a straight segment. Escape cancels the preview. Doors and windows attach to façades. Set the shape and inset of an opening in the inspector. Drag a window down to the ground to turn it into a door. Click a roof with Window to add a dormer.
- Choose Select and click a surface to outline its owner and open its properties on the right. Drag the object to move it. Hold Shift to bypass building alignment. Drag doors, windows and chimneys along their host.
- Choose **Move**, **Rotate** or **Scale** before or after picking an object. The tool stays active when you select another object. Dragging stops at the map edge without resizing the selection. **Erase** removes the object you click. Drag a colored axis to constrain movement or scaling, the center square for uniform scale, or the ring for rotation. Hold Shift to rotate in 15° increments. Q and E turn the selection by 5°.
- With **Select**, click a wall face, fence, path or river to edit its spline. The transform tools act on the entire spline. Drag a handle to reshape it. Choose Straight or Curved for the segment leading to a selected point. Double-click the guide to insert a point, or choose Insert point and click once. Shift-drag a wall or fence handle to set its height. Use default clears that point's override and Flatten all clears every override.
- Drag a square endpoint onto the opposite endpoint to close a loop with at least three distinct points. You can also finish drawing at the starting point. Toggle Closed loop to reopen it.
- Right drag to orbit, middle drag or Shift and right drag to pan, and scroll to zoom. O changes projection. The top toolbar switches between orthographic, perspective and first-person views. In first person, walk with WASD and right-drag to look around. Toggle tilt shift there, or open World for lighting and terrain controls. Above a vertical span of 55 m, both camera modes use simpler shadows and skip ambient occlusion, tilt shift, bloom and antialiasing. Perspective estimates the span from camera height and field of view. Escape returns to selection.
- Click a spline handle and press Delete or Backspace to remove that point. The next point stays selected, or the preceding one if you removed the last point. A spline keeps at least two points. With no handle selected, Delete removes the whole object and its attachments.
- Choose **Door** and click where a road passes through a fence or wall. Fences get timber gates. Walls get gates or fitted doors according to their height. Use **Erase** on the gate to reopen the crossing. The door follows the crossing as you edit the road. Low walls leave road and river crossings open. Click a generated house door to set its width, inset and arch independently. Select a path to switch between Earth, Granite setts and Sandstone. Bridges follow the selected surface.
- While dragging a path, follow its highlighted centerline and point handles. The terrain and crossing rules apply to the provisional path as you draw.
- Ctrl+C and Ctrl+V copy and paste the selection with its settings and attachments. Command works on macOS. Ctrl or Command and Z undo the last edit. Add Shift to redo. Edits are in memory. Change the scene file to retain a layout.

## Building a scene

The town studies include [cfg/common.flecs](cfg/common.flecs), a seasonal palette and [cfg/editor.flecs](cfg/editor.flecs). [cfg/stage.flecs](cfg/stage.flecs) sets up terrain, views and lighting. [cfg/kit.flecs](cfg/kit.flecs) holds the geometry, materials and placement rules. Set the initial lighting on `sun` with `TimeOfDay` and `LightPalette`.

Put the town inside the terrain and set `pcg.Area: {rule: town}` on its container. Add templates such as `Gable`, `Road`, `River` and `Rampart` as children. Use XZ coordinates in metres and rotations in radians. A region takes a footprint such as `pcg.rect(6, 4)`. A span takes a `Path3D` and optional `PathPoints` overrides. A river interpolates full channel widths in metres between knots. A zero uses the river’s default width. The engine computes dimensions and length from the authored geometry.

[The planting kit](cfg/plots.flecs) uses seeded rules for woodland canopy and understory, mixed brush, crop rows, and flowers with lilies in shallow water. For example, this field grows barley and cabbage in rows spaced about 0.8 m apart.

```flecs
PlantingPlot kitchen_garden(kind: Farm, width: 7, depth: 4, oval: false, row_spacing: 0.8, density: 1, seed: 42) {
  Position: {8, 0, 5}
}
```

To leave a clearing in all overlapping plots except the kitchen garden and keep any birches, add a sibling plot. The `skip` list uses plot names and `keep` uses plant assets.

```flecs
SubtractPlot clearing(width: 5, depth: 3, skip: ["kitchen_garden"], keep: [BirchStand]) {
  Position: {5, 0, 3}
}
```

Walls form piers where they meet and reserve space on building façades. A building beside a river can drive a millwheel. Buildings spanning a channel use the grade around their perimeter. Roads crossing rocky terraces cut a stepped flight into the hillside.

Forest, Vegetation, Farm and Flowers share [plant models](cfg/plot-plants.flecs) across plots. Each procedural plant uses one of three seeded variants. The renderer bakes an impostor for each variant and for the two reed models. In orthographic view, trees switch to full geometry below a vertical span of 18 m and smaller plants below 14 m. In perspective and walk modes, nearby plants use full geometry and fade into impostors with distance.

Moving a road, river or building clears plants from its footprint. Moving it away lets the same seed restore the planting. Road verges grow alongside plots, existing bank grass gives way at their edges, and market stalls and jars yield when planting occupies their clearance.

The kit declares contacts under `pcg.Rule town`. A matching pair emits a template on the first instance, in the frame of the crossing. The `gates` property on ramparts and fences lists roads that get gate leaves. Doors, windows, dormers and chimneys are children of their host. The `pcg.Claim` and `pcg.Attach` components decide where to place details. Banners, laundry and trim use `pcg.SocketFrame`, `pcg.At` and `pcg.Link`.

Each build action declares a `PlacementTool` with its template, initial values and placement constraints. Hover and click use that declaration. A `PlacementSocket` can offer a different object at a specific location, as wall openings do for gates.

The editor keeps selection, tools and history in `editor[Workbench]`. Its functions change the same template properties, paths and transforms as the scene file. Changes stay in memory.

## Checking the port

```sh
BOX_HEADLESS_ONLY=1 bake3 run test/cpu/scene --local-env -- Pcg -j 12
bake3 run apps/boxrun --local-env -- --headless --fail-on-error --frames 8 etc/scenes/pcg-medieval/full-scene.flecs
python3 tools/integration.py visual --cfg release --dir test/integration/visual/pcg-medieval --frames 60 --size 640x400 --jobs 1
```

The headless tests build a separate assembly kit in [pcg_templates.flecs](../../../test/assets/world/pcg_templates.flecs). They cover interface values, contact updates, claims, attachments, clearance, supports, spans, socket links and cutouts.
