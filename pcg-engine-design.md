# Towns as script, the engine as geometry

Box PCG becomes a generic engine that knows space and shape. Everything medieval moves into a kit of Flecs script templates. A door is an arch frame that cuts its own hole in the wall, in the shader, wherever it is moved, turned or scaled.

This is a proposed design. Component names and script are a sketch; none of it is implemented yet.

## The engine answers where and what shape; the kit decides what it is

The engine owns grammar, spatial queries, geometry, cutouts and rendering, and has no idea what a house is. The kit is script: templates for houses, roads, ramparts, rivers, gates and doors, with their own props. A scene picks a kit and places sites. Values flow down as interface members the engine writes, and back up as primitives and cutouts the templates set.

*Three layers: a scene uses the kit's templates and rules; kit templates set engine primitives and cutouts; the engine writes region, span, crossing and socket values back into the templates.*

Down: templates and rules, primitives and Cutout. Up: interface values the engine computes. Nothing in the engine names a kit template.

## Same expressiveness, without the hard-coded network

The current `pcg.Network` can build everything the medieval scenes show, but town rules live in C and every new idea needs an engine change. Each row is a flaw and its replacement.

| Today | In the new design |
|---|---|
| Sites are entries in a vector, referenced by integer ids | Every site is an entity; references are entity handles |
| 15 site kinds in a C enum | Rules select by template, matching derived templates |
| One field means different things per kind: `elevation` is a building's base, a door's floor, a window's height or a chimney's place across the roof | Each template has named props with defaults |
| Floors, bays, galleries and crowns are decided in C | Kit templates decide them; parent constraints pass values down |
| 30 contact ops with responses built into the engine | A contact is a query plus a template to emit |
| Facades are tessellated around every opening | Plain walls; openings cut in the shader by their own frames |
| Any edit regenerates the whole network; while dragging, a preview stands in until release | Reactive templates rerun only what depends on the edit |
| Every wall, window and roof is generated as unique vertices, merged into grid cells | Shared meshes per primitive and value, with a per-instance list of cuts |
| Courses, tiles, crowns and glazing are contact ops tied to site kinds | Detail modules that work on any mesh, set by templates |

## Engine features

Each of these is generic: it would serve a castle kit, a modern city kit or a sci‑fi kit without change.

### Rules select by template

What something is, for the grammar, is its template: `Road`, `Rampart`, `River`, `Gable`. Today these are 15 values of a C enum. A derived template is a subtype of its base, and the engine follows that like any Flecs query does, so a rule that names `Road` also matches a `Lane : Road`. A category with no geometry of its own is a template with an empty body. Contacts, distance relations, `pcg.Clear`, `pcg.Attach`, `pcg.Link`, `Plumb` and the lookups select by template.

```
template Street : pcg.Span {}

template Road : Street {
  prop surface: entity = cobbles
}

template Lane : Road {
  prop width: f32 = 1.2
  prop surface: entity = mud
}

lanes { pcg.Contact: {from: Rampart, to: Street, emit: Gate} }
```

### Interfaces carry what the engine knows

An interface is a plain struct that kit templates inherit from. The engine fills only its members, by name, through reflection. Props a template adds stay its own: the engine never sees roof rise, floor count or finish. The engine also places the instance: its frame is at the site, crossing or socket, so a template draws at its local origin.

| Interface | Members the engine writes | Instance frame |
|---|---|---|
| `pcg.Region` | `footprint` (PlanPoint[]), `round`, `width`, `depth`, `grade` (the ground at the centre, in the instance frame), `seed` | Centre of the region, +Z toward its front |
| `pcg.Span` | `length`, `width`, `max_width`, `seed`; the path itself is a `Path3D` on the instance, with `PathPoints` for its section | Start of the path |
| `pcg.Crossing` | `host` and `other` (entities), `angle`, `width` and `height` of the other site, `span` (thickness of this one), `station` and `side` on this one, `ground`, `rise` and `water` there, `end` (the other site ends here), `seed` | The meeting point on this site, +Z across it |
| `pcg.Socket` | `width`, `height`, `index`, `seed` | The socket frame |
| `pcg.Claimed` | `width` and `height` of the space won, after merging or growing; `wrap_width` round a corner, 0 for none | Centre of the space won, on the claiming entity's plane |
| `pcg.Attached` | `type` of the instance it attached to; `top` of that surface above the attach point | On the surface, +Z away from it |

### The grammar emits templates

The existing grammar (`Rule`, `Place`, `Lots`, `Split`, `Inset`, `Along`, `When`) stays. An item becomes a `value`: a prefab as today, or a template with arguments. When the template derives from the interface that matches the element (a lot is a `pcg.Region`, an edge is a `pcg.Span`), the engine fills it in. The rule's author picks the style; the engine supplies the geometry. Every production that places an instance (`Scatter`, `Cluster`, `Along`, `Place`) has the same `placement`: tilt to the ground, a turn and a scale range relative to the frame it gives, a sink, and placing on water. A rule exists to choose or combine, not to set how one prefab sits.

```
pcg.Rule lane_houses {
  pcg.Lots: {along: [lane], width: {6, 9}, depth: {7, 11}, setback: 1, emit: house}
}

pcg.Rule house {
  pcg.Place: {items: [
    {Gable(floors: 2), 3},
    {Gable(floors: 3, walls: Timber), 2},
    {Gable(form: RoofHip, round: true), 1}
  ]}
}
```

### Contacts find meetings and emit a response

A contact is a spatial query between two templates plus the template to place where they meet. The engine finds every point where a wall crosses a road, a road crosses a river or a path reaches a facade, and instantiates the response there as a child of the first site, with a `pcg.Crossing` filled in. What a gate or bridge looks like is entirely in the kit. The first matching contact wins, as today.

```
pcg.Rule meetings {
  gate { pcg.Contact: {from: Rampart, to: Road, emit: Gate} }
  bridge { pcg.Contact: {from: Road, to: River, emit: Bridge} }
  door { pcg.Contact: {from: Gable, to: Road, emit: Door} }
  stair { pcg.Contact: {from: Terrace, to: Road, emit: Stair} }
  join { pcg.Contact: {from: Gable, to: Gable, emit: Union} }
}
```

### Sockets are declared by templates

A socket is a named attachment frame. A window template declares a sill socket, a facade declares sign sockets, a roof declares chimney sockets. `pcg.At` attaches dressing to sockets of a kind, with `orient` and `stretch`, as it does now. The attached template gets a `pcg.Socket` with the frame's size. Sockets replace host ids, side indices and per-kind `elevation` fields.

```
template Window : Bay {
  prop width: f32 = 0.8
  sill {
    Position: {0, 0, 0.18}
    pcg.SocketFrame: {kind: Sill, width: width}
  }
}

template FlowerBox : pcg.Socket {
  Box: {x: width, y: 0.22, z: 0.24}
}

pcg.Rule flowers {
  pcg.At: {kind: Sill, emit: FlowerBox, orient: true, stretch: true}
}
```

### Claims and attachments emit what they win

Windows, doors, signs and stalls compete for facade and ground space with `pcg.Claim`; ivy and lanterns look for a wall with `pcg.Attach`. The authored instance holds only its props and the request: a window exists at this place, this size. What it builds is a template declared in its scope, before the claim that names it, and given its values as arguments. The engine places that template as a child at the resolved frame when the claim wins, with `pcg.Claimed` filled in: the width after merging or growing, the width wrapped round a corner. When the result changes it updates those members; when the claim loses it deletes the child. An attachment emits one template on a surface, with `pcg.Attached`, and another when none is in reach.

```
template Window : parent Gable {
  prop u: f32 = 0.5
  prop wide: f32 = 0.78
  prop tall: f32 = 0.96
  prop finish: entity = oak

  template body : pcg.Claimed {
    prop finish: entity = oak
    ArchFrame: {x: width, y: height, z: 0.16, thickness: 0.07}
    Rgb: finish[Rgb]
    Cutout: {mode: CutSolid}
  }

  Position: {pcg.facade(footprint, round, 0, u, 0).position.x, 1.2, 0}
  pcg.Claim: {group: Facade, size: {wide, tall, 0.2}, slide: 0.48, merge: 0.21, wrap: true,
    emit: body(finish: finish)}
}

template Lantern {
  template sconce : pcg.Attached {
    pcg.SocketFrame: {kind: Lamp}
  }

  template pole {
    pcg.SocketFrame: {kind: Pole}
  }

  pcg.Attach: {types: [Gable, Rampart], reach: 1.2, emit: sconce, emit_free: pole}
}
```

### Ground and water belong to the terrain

The terrain already shapes and paints ground along paths and in shapes. `TerrainModifier` flattens, raises, lowers and smooths a band along a `Path3D`, following the path's heights or the ground below it, only cutting or only filling. `TerrainArea` paints a biome in the same band. A `River` puts both on itself, sharing its path; rules emit the same through `pcg.Grade` and `pcg.Stamp`.

The one addition is water as a terrain layer. `TerrainWater` gives a water level in a shape: fixed for a pond or moat, following the path for a river. The terrain draws the surface with the existing `Water` material wherever the level is above the ground. Shorelines then follow every edit of the height stack, the depth at each sample drives colour and foam, rules can ask how deep the water is, and water streams and changes detail with the terrain tiles. Water off the terrain, such as a fountain or a stone canal, stays a mesh with the `Water` material.

```
template River : pcg.Span {
  prop depth: f32 = 0.9
  prop bank: entity = mud
  TerrainModifier: {op: ModifierFlatten, target: TargetPath, height: -depth, limit: LimitCut, width: width, falloff: 1.5}
  TerrainArea: {biome: bank, width: width + 2.4, falloff: 0.8}
  TerrainWater: {material: river_water, target: TargetPath, height: -0.25, width: width}
}
```

### Reactive editing, not regeneration

Every site is a template instance, so an edit writes a prop and Flecs reruns only what depends on it, keeping entity handles stable. Dragging a door's width rewrites that door's frame and one cut record; the wall mesh is untouched. Dragging a point of a road updates the road, and the engine rewrites the `pcg.Crossing` of the gates and bridges on it.

1. **Drag.** The editor writes `width` on one Door.

1. **Rerun.** Only the Door body re-evaluates.

1. **Upload.** One ArchFrame mesh and one cut record change.

## New and extended geometry primitives

Templates compose geometry but do not generate meshes. These are the primitives a kit needs that Box does not have yet, or has only in part. Each one also says what cut shape it gives a `Cutout`.

| Primitive | Status | What it does | Cut shape |
|---|---|---|---|
| `Shell` | New | Walls around a footprint, open at the top. Polygon or round, with a segment count. With a `roof`, it fills the gable ends up to the roof's underside, using `box_roof_edge`. | Footprint prism up to the roof |
| `Roof` | Extend | Today a straight skeleton over 3 to 6 convex corners. Add concave and round footprints, a `flare` that turns the faces out toward the eaves, and `columns` to quantise a sag. Keep sag and half hips. | Footprint × height profile |
| `TerrainWater` | New | A water level in a shape, as a layer of the terrain stack, drawn with a `Water` material where it is above the ground. | None |
| `PathPoints` | New | A width and height per point of a Path3D, read by terrain, water and sweeps. | None |
| `Courses` | New | Splits a mesh's faces into ashlar, rubble, brick, timber framing, planks or a lead lattice, around any cuts on it. Replaces `FitCourses`, `FaceCourses`, `FitFrame` and the masonry, plank and pane shading of `architectural.wgsl`. | None |
| `Tiles` | New | Rows of shingles or slates along the faces of a Roof, stopping at cuts. Replaces `TileSurface`. | None |
| `Foliage` | New | A trunk, branches and lobes of leaf cards around a canopy. Replaces `FillVolume`. | Its canopy sphere |
| `Rock` | New | A faceted crag. Replaces `RockFace`. | Its prism |
| `Cloth` | New | A waving sheet with a pointed hem. Banners and laundry; replaces `pcg.Pennant` and `pcg.Drape`. | None |
| `Plumb` | New | Extends a primitive down to the first surface below, or moves it there. | Unchanged |
| `Sweep` | Extend | A profile along a `Path3D`, for walls, copings, rails and ropes. Add `section`, so the profile follows PathPoints; the path defaults to the nearest ancestor with a Path3D. | Silhouette texture |
| `Arch, ArchFrame, ArchPanel` | Exists | Openings, frames, leaves and glass. | Filled arch outline |
| `Box, Cylinder, IcoSphere, Cone, Torus, Stairs` | Exists | Bodies, posts, steps, dressing. | Their volume; a torus by its outer surface |
| `TerrainModifier, TerrainArea` | Extend | Carving, raising and painting terrain, also emitted by rules as `pcg.Grade` and `pcg.Stamp`. Add `section`. | None |

## Cutouts: any primitive removes material from a target

A `Cutout` on an entity with a primitive turns that primitive into a hole. The hole takes the entity's world position, rotation and scale, so it always matches the frame or body it belongs to, with nothing authored twice. The target is a field of the component.

### The component

The cut shape comes from the primitive on the same entity: an `ArchFrame` removes its whole filled arch, not only the frame band. A cut never removes material from its own entity or its descendants, so a frame never erases itself.

| Field | Meaning |
|---|---|
| `target` | The entity whose geometry, with its descendants, loses material. Omitted: the nearest ancestor whose subtree has geometry, such as the building a window belongs to. |
| `shape` | The entity whose primitive and transform give the cut shape. Omitted: this entity. A `Union` uses its host building as the shape. |
| `mode` | `CutSolid` removes the primitive's volume. `CutProjected` removes its outline extruded along `axis`. |
| `axis` | For CutProjected: the local axis, `CutX`, `CutY` or `CutZ`, the outline is extruded along. Default CutZ. |
| `depth` | For CutProjected: length of the extrusion, centred on the entity. 0 cuts through the whole target. |
| `fill` | `CutOuter` removes a hollow primitive's whole outline, frame included. `CutInner` removes only its opening. |
| `grow` | Metres added around the shape, to leave a gap or tuck a cut under trim. Default 0. |
| `hidden` | The shape entity cuts but is not drawn, as for the gap of a gate. |

### Solid and projected

**Solid** removes everything inside the primitive's volume. A door frame deeper than its wall cuts exactly that wall, and the frame covers the reveal. A dormer body removes the roof where it sits. **Projected** extrudes the primitive's outline along one of its local axes, which suits a thin frame on a thick wall or a cut along a slope. To project at an angle, rotate the cutter. Try both in the demo above: projected with no depth limit also opens the back wall.

```
template Door : pcg.Crossing {
  prop clear: f32 = 2.1
  prop style: ArchStyle = ArchRound

  frame {
    ArchFrame: {x: width + 0.2, y: clear, z: span + 0.16, thickness: 0.12, style: style}
    Cutout: {mode: CutSolid}
  }
  leaf {
    Position: {0, 0, -span * 0.25}
    ArchPanel: {x: width, y: clear - 0.05, z: 0.06, style: style}
  }
}
```

### Inside the shader

The test is inside or outside, never a distance, so it stays cheap and exact under rotation and non-uniform scale. Each cut stores the inverse of its world transform, a shape kind with a few parameters, and world bounds. A fragment moves into the cutter's space with one matrix multiply and runs one analytic test. Bounds reject most cuts before that. It needs storage buffers and `discard` only, which are core WebGPU in the browser and natively.

```
struct Cut { inv: mat3x4f, kind: u32, mode: u32, axis: u32, depth: f32, size: vec4f, lo: vec3f, hi: vec3f }
@group(1) @binding(4) var<storage, read> cuts: array<Cut>;

fn cut_out(range: vec2u, world: vec3f) -> bool {
  for (var i = range.x; i < range.x + range.y; i++) {
    let c = cuts[i];
    if (any(world < c.lo) || any(world > c.hi)) { continue; }
    var p = vec4f(world, 1.0) * c.inv;
    if (c.mode == 1u) {
      if (c.depth > 0.0 && abs(p[c.axis]) > c.depth * 0.5) { continue; }
      p[c.axis] = 0.0;
    }
    if (cut_inside(c.kind, c.size, p)) { return true; }
  }
  return false;
}
```

### One frame, every pass

A hole must be a hole everywhere it is seen, or a shadow falls through a doorway that the camera sees as open.

1. **Collect.** On the CPU, each target instance gets the cuts whose bounds overlap it, as a range in a storage buffer next to its instance data.

1. **Variant.** Instances with cuts draw with a `BOX_CUTOUT` shader variant; others keep early depth testing.

1. **Discard.** Every pass that draws the mesh calls `cut_out`: depth prepass, color, shadow cascades, planar reflections, probes and impostor bakes.

1. **Mirror.** The same tests in C keep picking, colliders and navigation consistent with what is drawn.

### Shapes without an exact test

Every primitive in the table above has an analytic inside test. A `Lathe`, `Loft`, `Sweep` or `Mesh3`, or a whole prefab used as one cutter, can be cut by its silhouette: the engine rasterizes it once along the chosen axis into a layer of a distance texture array, cached by mesh, and the shader samples it. Those cuts are always projected.

Trimming overlapping buildings uses the same mechanism. A `Union` response gives each building a solid `Cutout` of the other's shell and roof, so walls and roofs inside the other building disappear without boolean geometry.

## The kit: buildings, openings and styles as templates

What `architecture.inl`, `layout.inl`, `contacts.inl` and the other files in `src/pcg/network` decide in C today becomes script that an artist can read and change.

### A building is a template

`Gable` derives from `pcg.Region`, so a lot, a split or a hand-placed site can produce it. A hip roof is a different `form`, a round tower is a round footprint, a flared roof is a profile. Floors are children.

```
template Gable : pcg.Region {
  prop height: f32 = 4.7
  prop form: RoofForm = RoofGable
  prop rise: f32 = 2.4
  prop sag: f32 = 0
  prop round: bool = false
  prop walls: value(WallStyle) = Plaster
  prop roofing: value(Roofing) = Shingles
  prop bays: value(Bay)[] = [Window, Window, Shutters]

  const floors = max(1, floor((height + 0.45) / 2.35))

  Shell: {footprint: footprint, round: round, height: height, thickness: 0.3, roof: roof}
  walls: {}
  roof {
    Position: {0, height, 0}
    Roof: {footprint: footprint, round: round, form: form, pitch: atan2(rise, depth / 2), sag: sag, overhang: 0.4}
    roofing: {}
  }
  for f in 0..floors {
    "floor_{f}" { Floor: {level: f} }
  }
}
```

### Facades are a hierarchy of parent-constrained templates

A `Floor` reads its building's props, a `Bay` reads its floor's. Reads are reactive: raising the building's height moves every window. This replaces `RepeatBays`, `FitGlazing` and `MountSill` in C. Each window cuts the shell, its nearest ancestor with geometry.

```
template Floor : parent Gable {
  prop level: i32 = 0
  const y = level * 2.35
  for side in 0..footprint.count() {
    const edge = pcg.edge(footprint, side)
    const n = max(1, floor(edge.length / 2.1))
    for b in 0..n {
      "bay_{side}_{b}" {
        Position: pcg.along(edge, (b + 0.5) / n, y + 0.9)
        Rotation: {0, edge.yaw, 0}
        bays[pcg.pick(seed + level * 31 + side * 7 + b, bays.count())]: {}
      }
    }
  }
}

template Bay : parent Floor {}

template Window : Bay {
  prop width: f32 = 0.8
  prop height: f32 = 1.1
  frame {
    ArchFrame: {x: width, y: height, z: 0.42, thickness: 0.08, style: ArchFlat}
    Cutout: {mode: CutSolid}
  }
  glass { ArchPanel: {x: width, y: height, z: 0.02, style: ArchFlat} }
}
```

### Styles and finishes are values

A style is any template deriving from an interface: `WallStyle` has `Plaster`, `Timber`, `Ashlar`; `Roofing` has `Shingles` and `Slate`. A list of them, `value(Bay)[]`, is a style set a building picks from by seed. Seasons and weathering are scene files that pass different finishes and add dressing rules, as `cfg/autumn` and `cfg/weathered` do today.

```
struct WallStyle(finish: entity)

template Timber : WallStyle {
  prop finish: entity = ochre_plaster
  prop beam: entity = dark_oak
  Courses: {pattern: CoursesTimber, frame: beam[Rgb], infill: finish[Rgb], spacing: 0.9}
}

template Ashlar : WallStyle {
  prop finish: entity = limestone
  Courses: {pattern: CoursesAshlar, stone: finish[Rgb], height: 0.32, jitter: 0.2}
}
```

### Crossings become gates, bridges and doors

A `Gate` lands on the wall where a road crosses it, with the road's width and clearance. It sizes its arch from them and cuts the wall. It can add a portcullis, towers or battlements without the engine knowing.

```
template Gate : pcg.Crossing {
  prop towers: bool = true
  arch {
    ArchFrame: {x: width + 0.8, y: height + 0.6, z: span + 0.4, thickness: 0.55, style: ArchRound}
    Cutout: {mode: CutSolid}
  }
  if towers {
    Tower left(height: 7) { Position: {-(width / 2 + 1.6), 0, 0} }
    Tower right(height: 7) { Position: {width / 2 + 1.6, 0, 0} }
  }
}
```

## Every feature of full-scene.flecs, and where it lives

An inventory of what `full-scene.flecs` uses, with the files it includes (`stage`, `kit`, `weathered`, `summer`), leaving out the editor. Its 254 sites are all rewritten in `full-scene-new.flecs` with the same values; the last column names the template or type that builds each feature there. The new types and their members are in `box_model_new.h`. The two files and this page use the same names.

See [`full-scene-new.flecs`](full-scene-new.flecs).

See [`box_model_new.h`](box_model_new.h).

| Feature | In full-scene.flecs | In full-scene-new.flecs |
|---|---|---|
| **Stage and terrain** | | |
| Daylight | TimeOfDay 15.85 h on day 203, LightPalette, sun and ambient light from daylight, clear colour from the backdrop | Unchanged |
| Night | `night` from daylight: glowing panes, lantern emission, lantern lights | The same const; Emissive on glass and lamps, PointLight in Sconce and LampPost |
| Effects | GTAO, SMAA, depth of field, bloom, grading, vignette, two shadow cascades, ortho camera | Unchanged |
| Ground | 64 × 44 m flat terrain, grass biome, a `meadow` mask from a Step of the distance to the centre, plinth with board edges | Unchanged |
| Grass | Grass field on mask channel 1 of the ground | Unchanged |
| Rivers | 3 channels with per-knot width and depth: a cut along the bed (width 12 % and falloff 44 % of the widest point, ragged edge), a path-biome band, a water mesh at −0.025 | `River`: TerrainModifier with `section: SectionUniform`, TerrainArea, TerrainWater; depth in the Path3D, widths in PathPoints |
| Roads | 11 strips painted as a biome band with per-knot width, no height change | `Road`: TerrainArea following PathPoints |
| Raised ground | 3 plateaus: a raised ellipse, 25 crags around each, no water on top | `Terrace`: Ellipse, TerrainModifier, Rock with pcg.Clear |
| **Routes** | | |
| Splines | Centripetal Catmull-Rom, straight knots (wall 34), a closed loop (fence 39), up to 32 points | Path3D with `PathCentripetal` and `PathLine` segments, `closed` |
| Per-point section | River width and depth, road width, wall and fence height, interpolated monotone along the length | PathPoints, PathSection |
| Wall style along a wall | Rubble up to 1.18 m on walls up to 0.62 m thick, castle from 2.85 m on walls from 0.68 m thick, plain between, changing along one wall | `Rampart` with pcg.Runs: RubbleRun, PlainRun, CastleRun |
| Castle wall | Base course, band, string course under the top, merlons fading in between 2.85 and 3.3 m, buttresses | CastleRun: Sweeps with SectionUniform and SectionOffset, Merlon and Buttress along the run |
| Wall faces | Ashlar courses, coping on plain and castle runs, fieldstone rubble | Courses (Ashlar, Rubble), coping Sweep with SectionOffset |
| Fences | Posts at equal steps of at most 0.88 m, rails, a brace every third bay, metal bands | `Fence`: pcg.Along AlongDivide with FencePost and FenceRail |
| Hidden under buildings | Wall and fence slices inside a building are not drawn | Hidden contact: Cutout with the building as shape |
| **Buildings** | | |
| Forms | 21 gable and 15 hip sites, 9 of them round | `Gable` with `form`; round from pcg.Region |
| Roofs | Rise in metres, sag (13), flare (6), open tops (2), tiles on every roof, ridge, eave and rake trim, barge boards, king posts | Roof with rise, sag, flare, columns; Tiles; RoofTrim |
| Facades | Stone (masonry, or a hip that is not timber), rendered stone (2), timber framing on the rest, plaster | Courses Ashlar with `keep` for rendered, Courses Timber, plaster PbrTextures |
| Floors | Count and height from the wall height | consts of Gable |
| Bays | On 26 buildings, windows per face and floor where the facade is free | Bay windows in Gable with pcg.Claim |
| Galleries and crowns | 6 galleries, a crown of merlons on tall stone hips, an inset roof, a flag at the peak | Crown; Pennant socket |
| Raised buildings | 9 with an elevation: on plateaus, on other buildings (112, 115), sunk (118, 136); platform, posts down to the ground or a roof, knee braces, corbels | Position y; Supports with Plumb and pcg.nearest |
| Buildings that overlap | Joint posts where walls cross, windows cleared, chimneys nudged away, nests on roof seams | Seam, Meeting (Cutout and nest), pcg.Claim avoiding volumes |
| Shops and banners | 5 storefronts: flat windows, a sign, market stalls; a banner per face on walls from 4.2 m | DoorDressing, FreeBanner, Banner with Cloth |
| **Openings** | | |
| Placed doors | 22 doors with side, u, style and inset 0.08; Auto style; 2 upper-floor doors that grow balconies | EntryDoor with `story`, Doorway, Balcony |
| Road doors | Where a road reaches a facade: width from the road, drain grates in water, steps when raised | Entrance contact, RoadDoor, DoorDressing |
| Windows | 25 with side, u and height; low ones become doors; corner and merged windows; pointed tracery on plain stone | Window with pcg.Claim (slide, merge, wrap) |
| Attic windows | On gable ends with a rise of at least 1.5 m | AtticWindow |
| Dormers | 9, at roof position x, z | Dormer with pcg.raycast and Cutout |
| Chimneys | 12 at u along the ridge, external past the gable, nudged near neighbours, smoke | Chimney, Flue socket, StackBrick |
| Window and door dressing | Shutters and planters except on plain stone, lamps either side of doors, pots or produce | Window and DoorDressing sockets |
| **Crossings** | | |
| Wall gates | Arch or gap by wall height; 4 with doors, arched leaves or a timber gate | WallOpening, StoneArch, GateLeaves, Rampart `gates` |
| Water arches | Walls over rivers | WaterArch |
| Fence gates | A gap and a handcart | FenceGate |
| Bridges | A plank bridge with railings or stepping stones, by river and road width | StreamCrossing |
| Steps | Roads climbing onto plateaus; road ends at low gallery towers | Steps; Entrance |
| Piers and rail joints | Where a wall meets a building, where a fence meets a wall | Pier, RailJoint |
| Lines | Bunting and laundry between facing windows | pcg.Link: Bunting, Laundry |
| **Scatter and dressing** | | |
| Ivy | 8, on the nearest wall, else flowers | Ivy with pcg.Attach |
| Lanterns | 14, a sconce on the nearest wall, else a lamp post | Lantern with pcg.Attach |
| Flower beds | 31, with lilies where a bed reaches the water | FlowerBed with pcg.Area and pcg.When water |
| Trees | 61 with canopy, trunk, clearance and finish, as leaf clusters | Tree with Foliage and pcg.Clear |
| River edges | Gravel, banks, rushes and sedges along the channels | River's `river_edges` rule: pcg.Along on the span |
| Grass tufts | 1700 at random, away from roads, walls, water and buildings | `tufts` rule with ScatterRandom |
| Dressing | 19 At productions and the flowers, banks and reeds rules | `town` At rules; direct emits |
| **Finishes and output** | | |
| Finishes | 19 finishes of 9 colours each | Kit struct `Finish` |
| Signals | 41 signal kinds written to pcg.Matches, read by tests | Removed: tests query the emitted instances |
| Meshes and materials | Unique vertices merged into grid cells; masonry, tile, plaster, plank and glass materials in `architectural.wgsl` | Shared primitive meshes; Courses, Tiles and PbrTextures |

## Reference script: the whole design in two files

A kit and a scene, as small as they can be while using every part of the design once. An implementation is done when this runs as written and produces what the list below it describes. Where another section on this page sketches something differently, this script is the reference.

The biomes `cobbles`, `mud` and `meadow`, the texture graph `plaster`, the water material `river_water` and the prefab `apple_tree` come from the stage file, as they do today.

### kit.flecs

```
using box
module medieval

Sill {}
Flue {}

limestone { Rgb: {186, 180, 170} }
ochre { Rgb: {214, 178, 120} }
terracotta { Rgb: {162, 91, 73} }
slate { Rgb: {78, 84, 92} }

struct WallStyle(finish: entity)
struct Roofing(finish: entity)

template Plaster : WallStyle {
  prop finish: entity = ochre
  Rgb: finish[Rgb]
  PbrTextures: {albedo: plaster.image}
}

template Ashlar : WallStyle {
  prop finish: entity = limestone
  Courses: {pattern: CoursesAshlar, stone: finish[Rgb], height: 0.32}
}

template Shingles : Roofing {
  prop finish: entity = terracotta
  Tiles: {pattern: TilesShingle, color: finish[Rgb]}
}

template Slate : Roofing {
  prop finish: entity = slate
  Tiles: {pattern: TilesSlate, color: finish[Rgb], size: {0.3, 0.3}}
}

template Gable : pcg.Region {
  prop height: f32 = 4.7
  prop form: RoofForm = RoofGable
  prop rise: f32 = 2.4
  prop sag: f32 = 0
  prop flare: f32 = 0
  prop round: bool = false
  prop walls: value(WallStyle) = Plaster
  prop roofing: value(Roofing) = Shingles
  prop bays: value(Bay)[] = [Window]

  const floors = max(1, floor((height + 0.45) / 2.35))

  Shell: {footprint: footprint, round: round, height: height, thickness: 0.3, roof: roof}
  walls: {}
  roof {
    Position: {0, height, 0}
    Roof: {footprint: footprint, round: round, form: form, pitch: atan2(rise, depth / 2), sag: sag, flare: flare, overhang: 0.4}
    roofing: {}
    flue {
      Position: {width * 0.25, 0, 0}
      pcg.SocketFrame: {kind: Flue, width: 0.7}
    }
  }
  for f in 0..floors {
    "floor_{f}" { Floor: {level: f} }
  }
}

template Tower : Gable {
  prop form: RoofForm = RoofHip
  prop round: bool = true
  prop rise: f32 = 3.5
  prop flare: f32 = 0.35
}

template Floor : parent Gable {
  prop level: i32 = 0
  for side in 0..footprint.count() {
    const edge = pcg.edge(footprint, side)
    const n = max(1, floor(edge.length / 2.1))
    for b in 0..n {
      "bay_{side}_{b}" {
        Position: pcg.along(edge, (b + 0.5) / n, level * 2.35 + 0.9)
        Rotation: {0, edge.yaw, 0}
        bays[pcg.pick(seed + level * 31 + side * 7 + b, bays.count())]: {}
      }
    }
  }
}

template Bay : parent Floor {}

template Window : Bay {
  prop width: f32 = 0.8
  prop height: f32 = 1.1
  prop style: ArchStyle = ArchFlat
  frame {
    ArchFrame: {x: width, y: height, z: 0.42, thickness: 0.08, style: style}
    Cutout: {mode: CutSolid}
  }
  glass { ArchPanel: {x: width, y: height, z: 0.02, style: style} }
  sill {
    Position: {0, 0, 0.18}
    pcg.SocketFrame: {kind: Sill, width: width}
  }
}

template GothicWindow : Window {
  prop height: f32 = 1.6
  prop style: ArchStyle = ArchPointed
}

template Road : pcg.Span {
  prop surface: entity = cobbles
  TerrainModifier: {op: ModifierFlatten, target: TargetPathGround, width: width, falloff: 2, smooth: 12}
  TerrainArea: {biome: surface, width: width, falloff: 0.6}
}

template River : pcg.Span {
  prop depth: f32 = 0.9
  prop bank: entity = mud
  TerrainModifier: {op: ModifierFlatten, target: TargetPath, height: -depth, limit: LimitCut, width: width, falloff: 1.5}
  TerrainArea: {biome: bank, width: width + 2.4, falloff: 0.8}
  TerrainWater: {material: river_water, target: TargetPath, height: -0.25, width: width}
}

prefab rampart_outline {
  Path2D: {start: {-0.5, 0}, segments: [
    {kind: Line, end: {0.5, 0}},
    {kind: Line, end: {0.4, -1}},
    {kind: Line, end: {-0.4, -1}}
  ], closed: true}
}
prefab rampart_section { Profile2D: {outer: rampart_outline} }

template Rampart : pcg.Span {
  prop height: f32 = 5
  prop thickness: f32 = 1.4
  prop walls: value(WallStyle) = Ashlar
  Sweep: {path: this, profile: rampart_section, scale: {thickness, height}}
  walls: {}
}

template Gate : pcg.Crossing {
  prop clear: f32 = 3.2
  arch {
    ArchFrame: {x: width + 0.8, y: clear, z: span + 0.4, thickness: 0.55, style: ArchRound}
    Cutout: {mode: CutSolid}
  }
}

template Door : pcg.Crossing {
  prop wide: f32 = 1.1
  prop clear: f32 = 2.1
  prop style: ArchStyle = ArchRound
  frame {
    Position: {0, 0, span * 0.5}
    ArchFrame: {x: wide, y: clear, z: 0.12, thickness: 0.12, style: style}
    Cutout: {mode: CutProjected, axis: CutZ, depth: span * 2 + 0.2}
  }
  leaf {
    Position: {0, 0, -span * 0.25}
    ArchPanel: {x: wide - 0.1, y: clear - 0.05, z: 0.06, style: style}
  }
}

template Bridge : pcg.Crossing {
  deck { Box: {x: width + 3, y: 0.35, z: span + 0.6} }
  arch {
    Position: {0, -0.35, 0}
    Arch: {x: width + 3, y: 1.6, z: span + 0.4}
    Ashlar: {}
  }
}

template Union : pcg.Crossing {
  Cutout: {shape: host, target: other, mode: CutSolid}
}

template FlowerBox : pcg.Socket {
  Box: {x: width, y: 0.22, z: 0.26}
}

template Chimney : pcg.Socket {
  prop height: f32 = 1.6
  stack {
    Position: {0, height * 0.5 - 0.6, 0}
    Box: {x: width, y: height, z: width}
    Ashlar: {}
    Cutout: {mode: CutSolid}
  }
}
```

### scene.flecs

```
using box
using medieval

Road lane(width: 3.4) {
  Path3D: {start: {-25.2, 0, 0}, segments: [{kind: Line, end: {-4, 0, 3}}, {kind: Line, end: {26, 0, -2}}]}
}

River brook(width: 4.5) {
  Path3D: {start: {6, 0, -30}, segments: [{kind: Line, end: {10, 0, 0}}, {kind: Line, end: {7, 0, 30}}]}
}

Rampart east_wall(height: 5.2) {
  Path3D: {start: {20, 0, -16}, segments: [{kind: Line, end: {18, 0, 0}}, {kind: Line, end: {21, 0, 14}}]}
}

Gable inn(footprint: [{-4, -3}, {4, -3}, {4, 3}, {-4, 3}], height: 7.2, walls: Ashlar,
  roofing: Slate, bays: [Window, GothicWindow]) {
  Position: {-28.8, 0, 0}
}

Tower lookout(footprint: [{-2, -2}, {2, -2}, {2, 2}, {-2, 2}], height: 9.5) {
  Position: {-32.5, 0, 3}
}

pcg.Rule town {
  houses { pcg.Lots: {along: [lane], width: {7, 9}, depth: {12, 14}, setback: 1, gap: 1.5, emit: lot} }
  gate { pcg.Contact: {from: Rampart, to: Road, emit: Gate} }
  bridge { pcg.Contact: {from: Road, to: River, emit: Bridge} }
  door { pcg.Contact: {from: Gable, to: Road, emit: Door} }
  union { pcg.Contact: {from: Gable, to: Gable, emit: Union} }
  flowers { pcg.At: {kind: Sill, emit: FlowerBox, orient: true, stretch: true} }
  chimneys { pcg.At: {kind: Flue, emit: Chimney, orient: true} }
}

pcg.Rule lot {
  pcg.Split: {axis: AxisDepth, parts: [{size: 8, emit: house}, {flex: 1, emit: garden}]}
}

pcg.Rule house {
  pcg.Place: {items: [
    {Gable, 3},
    {Gable(height: 7, roofing: Slate), 1},
    {Gable(walls: Ashlar, bays: [Window, GothicWindow]), 1}
  ]}
}

pcg.Rule garden {
  pcg.Stamp: {biome: meadow, falloff: 0.5}
  trees { pcg.Scatter: {density: 6, spacing: 3, emit: apple_tree} }
}
```

### What it uses, and where

| Part of the design | In the script |
|---|---|
| Rules select by template | Contacts name `Rampart`, `Road`, `River` and `Gable`; socket kinds `Sill` and `Flue` are plain tags |
| pcg.Region | Gable and Tower, placed by hand and by `Lots`, `Split` and `Place` |
| pcg.Span | Road, River, Rampart, each with a `Path3D` |
| pcg.Crossing | Gate, Door, Bridge, Union, emitted by contacts |
| pcg.Socket | FlowerBox and Chimney, emitted by `pcg.At` |
| Template props, inheritance and overridden defaults | Tower from Gable, GothicWindow from Window |
| Kit interfaces and value props | `WallStyle` and `Roofing`; `walls: {}`, `roofing: {}`, `Ashlar: {}` |
| Style sets | `bays: value(Bay)[]`, picked by seed in Floor |
| Parent constraints | Floor on Gable, Bay on Floor, read `footprint`, `seed`, `bays` |
| Engine script functions | `pcg.edge`, `pcg.along`, `pcg.pick` |
| Grammar emitting templates | `Lots` to `Split` to `Place` with template items and arguments; `Stamp` and `Scatter` with a prefab |
| Contacts | Rampart × Road, Road × River, Gable × Road, Gable × Gable |
| Sockets declared by templates | `pcg.SocketFrame` on the window sill and the roof flue |
| Terrain | `TerrainModifier` and `TerrainArea` on Road and River; `TerrainWater` on River |
| New primitives | Shell, Roof with round and flare, Sweep with a profile, Courses, Tiles |
| Cutout, solid, default target | Window frame cuts the house shell; Chimney cuts the roof |
| Cutout, projected | Door frame through the wall, with `axis` and `depth` |
| Cutout, explicit target and shape | Union cuts the other building with its host's shell and roof |
| Existing primitives | ArchFrame, ArchPanel, Arch, Box, Path2D, Profile2D, Path3D |

### What running it must produce

- A cobbled, flattened band for the lane, following the ground.

- The brook carved below its path, with mud banks and a water surface whose shoreline is where the water level meets the ground.

- An ashlar rampart along the east wall, with a round gate arch cut through it where the lane passes.

- A bridge with an arch where the lane crosses the brook.

- Lots along the lane: a house at the front of each, picked from three weighted styles, and a meadow garden with apple trees behind it.

- The inn: three floors of ashlar under slate, flat and gothic windows mixed by seed, a door where the lane ends at its side, flower boxes under the windows and a chimney through the roof.

- The lookout: a round tower with a flared hip roof, overlapping the inn, with no wall or roof of either visible inside the other.

- Every opening cut in the shader, in shadows and reflections as well as the color pass.

### Edits it must handle

- Setting `inn.height` to 4.7: the inn drops to two floors, its windows, flower boxes, chimney and door follow, and no other site rebuilds.

- Moving a point of `lane`: the lots, houses and gardens along it, the gate, the bridge and the inn's door update; the inn itself does not rebuild.

- Moving `lookout` away from the inn: the Union disappears and both buildings are whole again.

- Changing `Window`'s default width in the kit: every window in the scene updates, and the walls' meshes stay the same.

- Changing `brook`'s path: the bed, banks, water and shoreline move with it.

### Rules the engine follows

- The engine writes only interface members, by name. On a hand-placed instance it keeps the authored `footprint` and `Path3D` and derives `width`, `depth`, `length` and `seed` from them.

- Contacts place their template as a child of the `from` site, at the meeting point. For each pair and way of meeting, the first matching contact wins; `meet` 0 matches any way. A contact between two sites of the same kind emits on both.

- An interface member shadows a parent prop of the same name. A relation never measures the site its rule runs on.

- Distances to a template are measured to the instance's shape: a span by its band, the path and half its width to each side; a region by its footprint; anything else by its geometry's bounds, or its origin when it has none.

- Claims resolve by priority, then in order; a forced claim always lands. A claim places nothing until it wins: its `emit` is instantiated as a child of the claiming entity when it wins, and deleted when it loses. A claim without `emit` only reserves space. A claim's own values never depend on its result.

- A template may declare templates in its scope. A nested template is an ordinary template whose name is only visible inside the template that declares it: it does not see that template's props or consts, takes its values as arguments, and is declared before it is referenced. Flecs script does not support this yet; the redesign adds it.

- `pcg.At` places its template as a child of the socket entity, in the socket frame.

- A cut never removes material from its own entity or its descendants.

- Nothing in the engine refers to a name defined in `kit.flecs`.

## Success criteria

The redesign is done when all six hold. Each comes with how it is checked.

### 1. The hard-coded system is gone

`pcg.Network`, `PcgSite`, `PcgSiteKind`, the `PcgOperation` contact ops, `PcgSignalKind` and `src/pcg/network` are deleted. Nothing keeps the old path alive beside the new one.

Checked by: the types and folder no longer exist, and the build and every test project pass without them.

### 2. No town-specific code in the core

No engine C or WGSL names a town concept: no houses, doors, gates, chimneys, rivers or battlements, and no medieval materials such as the masonry and window panes in `architectural.wgsl`. A new building style or contact response needs no engine change.

Checked by: engine tests use their own non-medieval fixtures under `test/`, and a second small kit (for example a modern street) builds on the same engine with no C changes.

### 3. Every scene is rewritten

Every scene in `etc/scenes/pcg-medieval`, the dioramas, the full scene and The Marches, is written with kit templates, rules and contacts, and runs.

Checked by: each scene opens in boxrun with `--fail-on-error`, and the scene tests are ported to the new system.

### 4. No loss of expressiveness

Every feature in the feature map above exists in the new system: each site kind, contact response, finish, season, weathering option and piece of dressing.

Checked by: a side-by-side walk through every scene confirms each feature is present, and the visual baselines cover each one.

### 5. Visual quality is the same or better

Each rewritten scene looks at least as good as today, with openings correct in shadows, reflections and distant views, and The Marches at least as fast in the README benchmark.

Checked by: `tools/integration.py visual` renders reviewed against today's baselines before new baselines are stored, and the README benchmark on every camera.

### 6. Editing is the same or better

Every editor action in the scenes' README still works: drawing paths, rivers, walls and fences, placing doors, windows and dormers, dragging attachments along their host, spline handles, transform gizmos, the inspector, and undo and redo. An edit updates only the sites it affects.

Checked by: the editor tests are ported, and an edit to one site is shown to leave unrelated instances and meshes untouched.
