# View

`box.view` (`BoxView`, `include/box/view.h`) holds the components that say what a frame draws:
`View` (a camera, its settings and post effects), `Scene` (a scene root and the shader features
it enables) and `Sector` (a part of a scene, `include/box/scene.h`, [sectors.md](sectors.md)).
Rendering itself lives in `box.render`.

## View

| Field | Type | Default (ctor) |
| --- | --- | --- |
| `camera` | entity | 0: a view without a camera is skipped |
| `clear` | `ClearSettings {enabled, color}` | off |
| `lighting` | `LightSettings` | enabled, baked, reflections, depth_prepass, atmosphere, fog_volumes on; environment intensity 1 |
| `shadows` | `ShadowSettings` | **disabled**; cascades 4, resolution 2048, max_distance 200, split_lambda 0.7, depth_bias 2, normal_offset 2, filter_size 3, fade 0.2, blend 0.1, refresh_budget 2 |
| `culling` | `CullSettings {enabled, occlusion, min_dimension_px, bounds}` | enabled, occlusion, 1 px, bounds |
| `effects` | `[{enabled, effect}]` | empty; entries are enabled by default, applied in list order |
| `debug` | `ViewDebug` | nothing drawn |
| `order` | i32 | 0 |
| `lod` | `LodSettings {levels, distances[4]}` | levels 0 (full detail) |

A C literal `View` skips the ctor: unlit, no culling, no debug.

```flecs
using box.camera
using box.view
using box.effects

view {
  bloom { Bloom: {intensity: 0.2, threshold: 1} }
  tonemap { Tonemap: {} }
  View: {
    camera: camera,
    clear: {enabled: true, color: {120, 150, 190, 255}},
    lighting: {enabled: true, environment: {source: sky, intensity: 0.6, background: false}},
    shadows: {enabled: true, resolution: 4096, max_distance: 120},
    effects: [{effect: bloom}, {effect: tonemap}]
  }
}

// screen space UI drawn over the 3D view (created later, same order)
hud_view { View: {camera: hud.camera, lighting: {enabled: false}, culling: {enabled: false}} }
```

### Settings details

- `LightSettings`: `enabled, baked, reflections, depth_prepass, atmosphere, fog_volumes,
  environment {source, intensity, yaw, background}, scene` (scene whose lights light the view, 0 for
  its own). `baked`, `reflections`, `atmosphere` only work for features the `Scene` enables.
  `depth_prepass` draws opaque meshes depth only first, then shades with an Equal test; `Gtao` needs it.
- `ShadowSettings`: cascades of the first directional light plus tiles of shadow casting spot lights.
  `cascades` max 4. `filter_size` 1..7 (even rounds up). `min_caster_texels` needs culling enabled.
  Cascades keep the static casters they rendered and render only what changed: casters that move,
  are added or removed, and the strips a moving camera brings in; casters with wind, skinning, a
  `DynamicTransform` or a `DrawRange` render in every frame. While the light direction changes,
  `refresh_budget` cascades render again whole per frame (0 for all).
- `CullSettings`: occlusion tests against what the view drew first in the same frame. Cascades cull by
  frustum only. `bounds` also skips whole batches whose world box is out of the frustum.
- `LodSettings`: shapes with segment counts (round shapes, RoundedBox, Bevel, Sweep, Loft, Lathe,
  shells); level i starts at `distances[i]` and halves segments of the previous level;
  `levels` at most `BOX_LOD_LEVELS_MAX` (4). Example: `lod: {levels: 3, distances: [0, 12, 36, 0]}`.

### Debug (`ViewDebug`, drawn after effects, not tone mapped)

| Field | Notes |
| --- | --- |
| `grid` | `GridSettings {enabled, height, cell_size 1, major_every 10, fade_distance 100, line_width 1, color, major_color}`; `cell_size` 0 draws none |
| `wireframe` | `WireframeOff`, `WireframeOverlay`, `WireframeOnly` (no shading, frustum/size culling only, no shadows/AO) |
| `wireframe_color`, `wireframe_width` | default white alpha 200, 1 px |
| `overdraw` | `OverdrawOff`, `OverdrawAll`, `OverdrawPlain`, `OverdrawCutout` heat map of the depth prepass |
| `light_probes`, `reflection_probes`, `probe_size` | Probe spheres the view samples (needs `lighting.baked` / `reflections`) |
| `bvh` | `BvhDebug {static_tree, dynamic_tree, ui_tree, mover_trees, leaves (default true), levels}`: spatial index boxes, static green, dynamic orange, UI magenta, the tree of each mover in cyan, oriented by the mover, with `levels` counted from its root; at most `BOX_VIEW_DEBUG_BOXES_MAX` boxes |

```flecs
View: {camera: camera, debug: {wireframe: WireframeOverlay, wireframe_color: {0, 255, 0, 255}}}
View: {camera: camera, debug: {grid: {enabled: true}, bvh: {dynamic_tree: true}}}
```

Enum constants are written in full in scripts (`WireframeOverlay`, not `Overlay`).

## Order and surfaces

- Views render by ascending `order`, then entity id (creation order); picking and input go the other
  way, so a higher order draws on top and is hit first. Order changes apply next frame.
- Reserved orders: `BOX_VIEW_ORDER_EDITOR` 1000000, `_FPS` 1500000, `_STARTUP` 1750000, `_CONSOLE`
  2000000. Game views stay well below (normally 0).
- A view under a surface's `view_root` renders only to that surface; other views render to the
  surfaces without a `view_root` (`docs/surface.md`).
- A screenshot of a camera a view renders includes the debug drawing; probe/reflection captures and
  bakes do not.

## Scene

`Scene` on an entity makes it a scene root; entities belong to their nearest ancestor with `Scene`
(scenes nest), else the default scene, configured via the singleton (`$ { Scene: {...} }`). A view
renders only its camera's scene, lit by that scene's lights.

A part of a scene that owns what stands in it, such as a room seen through a door, is a `Sector`
([sectors.md](sectors.md)), not a nested `Scene`: it is drawn with the scene around it.

All fields are false by default (smallest shaders); a shape needing a disabled feature draws as if it
did not have it. The lighting features apply to every mesh shader of the scene: `baked, reflections,
punctual_shadows, cookies, environment, aerial_perspective, planet_light`.
The material features are per mesh shader: each `MeshShader` (`box.material`) in the scene is one
shader that draws 3D shapes, with `alpha_cutout, blend, transmission, texture_blend,
triplanar, sheen, clear_coat, anisotropy, diffuse_transmission, fresnel, water, distortion,
texture_scroll, wind, texture_layers, planar_reflection, double_sided, surfaces, vertex_data,
draw_range, impostors`. A shape draws with the smallest one that has what it needs; a scene without
a `MeshShader` has the implicit `{surfaces: true}`. The terrain shader, which always draws the tiles
of a `Terrain` (`docs/terrain.md`), reads `Scene.terrain`: `texture_blend`, `triplanar`,
`texture_layers` and `draw_range`.

```flecs
$ { Scene: {baked: true, reflections: true, environment: true} }
// a 3D shape with a BlendMode or Opacity < 1 draws opaque without a MeshShader with its blend
shaders {
  plain { MeshShader: {surfaces: true} }
  blended { MeshShader: {blend: AlphaBlend, surfaces: true} }
}
```

Gotcha: a 3D feature that "does nothing" (alpha cutout, transparency, reflections) is usually a
missing `MeshShader` or `Scene` flag, or the view flag (`lighting.baked`, `lighting.reflections`) is
off.

## Layers

A layered world (near 1:1, a scaled layer of planets and orbits, a sky) is a `Scene` per layer, each
drawn by its own view. `LayerFollow {source, scale}` places an entity at its source divided by the
scale every frame, after the world transforms, so in the same frame as the source:

- The camera of a far layer follows the near camera: same rotation, fov and aspect ratio, its own
  near and far planes.
- A proxy in a far layer (a ship seen from far away) follows the entity of the near layer and also
  shrinks by the scale, so it can be the same shapes. Its descendants follow in the same frame.
- A follower gets `ManualTransform`, `DynamicTransform` and a `WorldTransform` (zero until its
  source is found). A source of 0 or not alive, or a scale of 0 or less, leaves it where it is.

Views draw by ascending order and clear their own depth. So: far layers get lower orders, nearer
views have `clear.enabled: false` and no sky (`lighting.atmosphere` and the environment background
off), and draw over. A `DrawRange` hands a shape over between layers: `far_: D` on the shape of
the near layer, `near_: D / scale` on its proxy. Both scenes need a `MeshShader` with `draw_range`
(the implicit shader of a scene has none, so without it the near shape never stops drawing).
Lights do not cross layers: give each scene its own sun.

```flecs
using box.camera
using box.view
using box.render
using box.material

near_shader { MeshShader: {surfaces: true, draw_range: true} }
scaled {
  Scene: {}
  shader { MeshShader: {surfaces: true, draw_range: true} }
  camera { Camera: {near_: 0.001, far_: 10000}, LayerFollow: {source: player.camera, scale: 6000} }
  freighter_proxy {
    LayerFollow: {source: freighter, scale: 6000}
    DrawRange: {near_: 0.5}         // the freighter itself has DrawRange: {far_: 3000}
  }
}
scaled_view { View: {camera: scaled.camera, order: -1, clear: {enabled: true}} }
```

## C API

- `box_view_compare(order_a, a, order_b, b)`: render order comparison (order, then id).
- `box_view_cursor_ray(world, view, origin, dir)`: cursor ray in a view, in `box.picking`
  (`docs/picking.md`).
