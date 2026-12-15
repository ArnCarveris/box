# Medieval PCG scenes

From the Box repository root, run

```sh
bake3 --local-env
bake3 run apps/boxrun --local-env -- etc/scenes/pcg-medieval/full-scene.flecs
```

Replace the filename with any scene below. The studies below open in the same editor. Press **H** to show or hide the controls.

| Scene | Source |
| --- | --- |
| [Full scene](full-scene.flecs) | Threewaters, a fortified market town with eight river crossings |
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

The nine original study layouts were missing. Their replacement inputs use the same Box operations as the full scene. Only Brookvale has an original solver fixture.

## Threewaters

The full scene covers 64 × 44 m, twice Brookvale’s area. The keep overlooks a market street between the two main bridges. Follow the river west to a ford through a low wall or east to a bridge under a single arch shared by the road and river. The south garden has a closed fence with three road openings.

The kit builds a timber bridge when the channel is wider than 2.15 m or the road is wider than 1.55 m at the crossing. Smaller crossings get stepping stones. The table lists site IDs for editing each combination.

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

`Network.cell_size` sets the horizontal spacing of the mesh grid in local meters. The default is 6. Buildings, roads, fences, walls and spans group their panels by center. Each tree stays together. The renderer uses the actual vertex bounds of each mesh, so geometry can extend past a cell edge. The named output holds the cell at the origin. Other occupied cells are its children.

The Marches generates 16 block designs. Each network uses a 40 m cell so each named output fits in a single mesh. Each placement inherits those meshes from the output prefabs. This lets the renderer batch repeated geometry and cull individual blocks.

The three detail levels use the same building sites. `DrawRange` crossfades over 12 m at each transition. Within 88 m, the construction kit generates roof tiles, doors, windows and framing. From 88 to 350 m, the scene keeps windows and framing and uses `Network.flat_trim` to draw rectangular trim, braces and roof edges as flat strips. Beyond 350 m, the scene keeps walls, roofs and towers. To compare the cost of trim alone, set both `flat_trim` values to `false` and repeat the benchmark.

## Editing

- Drag the vertical slider below the build menu to change local solar time. The middle of the track is noon. The clock above it shows the current time.
- Select an object to open the floating inspector. Click empty ground or press Escape to dismiss it. On smaller screens, scroll the build menu and inspector to reach the remaining controls.
- Adjust roof sag and flare on houses, toggle plaster on stone façades, or change the building finish. Select a tree to resize its canopy or change its trunk height.
- Pick a tool on the left. Click to place an object, or drag to draw a path, river, wall or fence. Hold Shift to draw a straight segment. Place doors and windows on a façade. Click a roof with Window to add a dormer.
- Choose Select and click a surface to outline its owner and open its properties on the right. Drag the object to move it. Hold Shift to bypass building alignment. Drag doors, windows and chimneys along their host.
- Use Move, Rotate or Scale in the inspector. Drag a colored axis to constrain movement or scaling, the center square for uniform scale, or the ring for rotation. Hold Shift to rotate in 15° increments. Q and E turn the selection by 5°.
- Click a wall face, fence, path or river to edit its spline. Drag a handle to reshape it. Double-click the guide to insert a point, or choose Insert point and click once. Shift-drag a wall or fence handle to set its height. Use default clears that point's override and Flatten all clears every override.
- Drag a square endpoint onto the opposite endpoint to close a loop with at least three distinct points. You can also finish drawing at the starting point. Toggle Closed loop to reopen it.
- Right drag to orbit, middle drag or Shift and right drag to pan, and scroll to zoom. O changes projection. G toggles walking with WASD and Q or E for height. Escape returns to selection.
- Click a spline handle and press Delete or Backspace to remove that point. The next point stays selected, or the preceding one if you removed the last point. A spline keeps at least two points. With no handle selected, Delete removes the whole object and its attachments.
- Choose Door and click where a road passes through a wall. The opening gets a timber gate or a fitted door according to the wall height. The door follows the crossing as you edit the road. Low walls leave road and river crossings open.
- While dragging a path, use the highlighted edges to see its new width and position. Terrain paint, crossings and vegetation update on release.
- Ctrl or Command and Z undo the last edit. Add Shift to redo. Edits are in memory. Change the scene file to retain a layout.

## Building a scene

The top-level Flecs files are runnable scenes. Each includes [cfg/common.flecs](cfg/common.flecs) and a seasonal canopy palette. To set the initial lighting, give `sun` a `box.atmosphere.TimeOfDay` and a `LightPalette`. See [Harvest Square](harvest-square.flecs) for an example.

[stage.flecs](cfg/stage.flecs) sets up the Box terrain, water, views, lighting and shader variants. [kit.flecs](cfg/kit.flecs) holds contact parameters, signal names, material palettes, prefabs and placement rules. [editor.flecs](cfg/editor.flecs) defines the controls and their tool commands. [weathered.flecs](cfg/weathered.flecs) enables individual overlapping tiles, beveled stone courses, leaf clusters, rock faces and smoke.

Set a Portal site's `host` to the wall ID and `crossing` to the road ID to attach it to a road opening. If the same road crosses a wall more than once, `u` selects the closest crossing along the wall, from 0 to 1.

In [kit.flecs](cfg/kit.flecs), `pcg.Drape` on `slotLaundry` controls the cloth palette, dimensions, spacing, folds and peg color. The `FitPost` rule uses `extent` for the maximum horizontal reach and drop of a timber brace, `clearance` for the allowed floor mismatch, and `spacing` for the distance between braces. The `CutOpening` rule uses `extent` for the low-wall threshold and the masonry clearance over the arch.

To change the hanging banners, edit `pcg.Pennant` on `slotSign` in [kit.flecs](cfg/kit.flecs). The `fold` and `point` fields control the depth of the central fold and the length of the pointed hem.

For custom window trim, `ArchFrame.ridge` sets how far the center of the molding projects from its edges, within the total depth `z`. Zero leaves the front flat. For example, `ArchFrame: {x: 1, y: 2, z: 0.2, thickness: 0.1, style: ArchPointed, ridge: 0.05}` gives a pointed frame a raised profile.

Each scene sets the sites on a `pcg.Network`. Give each site a unique positive ID. Coordinates use the XZ ground plane. Site rotation is in degrees. A stroke has up to 32 knots. An attachment refers to a host ID, side and normalized position along the side. A site's finish overrides the network palette.

The editor publishes its current site, selected point and transform mode in `pcg.Selection`. The Flecs controls send actions through `pcg.Tool` and slider values through `pcg.Adjustment`. Set `pcg.Editor.initial` to a site ID to open with that object selected. The optional `margins` pair reserves pixels on the left and right when fitting the initial network. The `guides` entity hosts the screen-space handles and lines. Add `box.view.Outline` to the scene view to style the selection.

The native solver reads `pcg.Contact` children of the rule entity. It builds mesh batches, updates terrain modifiers and the channel surface, then writes `pcg.Matches` and `pcg.Sockets`. A `pcg.At` production in a CPU `pcg.Area` emits a prefab at matching sockets. The `orient` and `stretch` options apply socket yaw and size. The stand-alone `pcg.Lancet` component takes a finish, width and height.

## Checking the port

```sh
BOX_HEADLESS_ONLY=1 bake3 run test/cpu/scene --local-env -- Pcg -j 12
```

The scene tests run headlessly. The environment variable makes Box fail if a test attempts to open a window. The sample test checks all 150 matches against the original solver's output in `test/assets/world/pcg-medieval.txt`. Each match must have the same rule name and owner, with each position coordinate within 0.0005 world units. Tests also cover the clock, inspector visibility, roof clearance, wall occlusion, selection outlines, spline editing, transform gizmos, build tools and undo.
