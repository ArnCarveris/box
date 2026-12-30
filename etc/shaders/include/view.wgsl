// Uniforms of a view: its camera and projection, ambient light, the cluster grid of its lights,
// its shadows, fog, water and temporal state. The light and cluster members are described in
// lights.wgsl, the shadow members in shadow.wgsl, spot_shadow.wgsl and point_shadow.wgsl, the
// cookie members in cookie.wgsl, the height fog in height_fog.wgsl. The includer declares the
// View uniform as view.
#pragma once

struct HeightFog {
    // rgb: linear fog color, a: density
    color: vec4f,
    // falloff, or for a Water the time of its water line, base height, max opacity, 1 when lit
    params: vec4f,
    // xyz: direction toward the sun, w: 1 when the scene has one
    sun: vec4f,
    // rgb: sun radiance times its inscatter
    sun_color: vec4f,
    // rgb: ambient light times its inscatter, or the light of the room of a Water (mode.w)
    ambient: vec4f,
    // 1 when the color comes from the atmosphere, phase g, sun and ambient inscatter
    atmos: vec4f,
    // x: the fragments that fog themselves (HEIGHT_FOG_ALL, HEIGHT_FOG_BLENDED), 0 without a fog,
    // y: 1 for the body of the Water the near plane reaches under, of one density up to the base
    // height, 2 in the mirror of its surface, z: 1 for an eye in a sector, which sees that body
    // through its windows, w: 1 for the body of a Water in a room
    mode: vec4u,
    // The ambient (xy) and the glow toward the main light (zw) of the sky a fog colored by the
    // atmosphere takes, the RGBA16F texels of its fog color, copied in by the view
    sky: vec4u,
    // The WaterCaustics of the Water of mode.y: the offset of its water frame in cells (xy), 1 over
    // its scale (z) and its phase (w)
    caustics: vec4f,
    // Their strength, 0 without any, their depth and the sector of the Water, 0 for the outdoors
    caustics_reach: vec4f,
};

struct View {
    view_proj: mat4x4f,
    view: mat4x4f,
    camera: vec4f,
    // x, y: render width and height in pixels, z, w: their inverse
    viewport: vec4f,
    ambient_sky: vec4f,
    ambient_ground: vec4f,
    // x, y: inverse projection scale of x and y, z, w: near and far of the depth slices
    cluster: vec4f,
    // x: directional lights, y: lights, z: 1 when lit, 0 unlit, above 1 the channel of an
    // impostor frame (impostor_channel), w: 1 for an orthographic camera
    lights: vec4u,
    // x, y, z: clusters per axis, w: reflection probes the clusters list, the first ones of the
    // reflection probe buffer
    grid: vec4u,
    // World to shadow clip space of each cascade, reversed Z: 1 is nearest the light
    shadow_matrix: array<mat4x4f, 4>,
    // Clip depth range of each cascade over its half extent
    shadow_depth: vec4f,
    // Depth added to the compared depth of each cascade
    shadow_bias: vec4f,
    // World distance a lookup in each cascade moves along the geometric normal at grazing
    // light
    shadow_offset: vec4f,
    // x: view depth the fade starts at, y: view depth the shadows end at, z: texel in uv
    shadow_params: vec4f,
    // x: margin the box of a cascade shrinks by in clip units, y: blend band at its edge in
    // half extents
    shadow_edge: vec4f,
    // x: cascades, 0 without shadows, y: width of the tent filter in texels
    shadow_config: vec4u,
    // x: reflection probes the view samples, 0 for none; the scene probe is the last of them when
    // there are more than the clusters list (grid.w); y: 1 when the view ignores tints; w: 1 when
    // the view renders into the texture of a Surface
    reflection: vec4u,
    // Aerial perspective: x km per world unit, y the inverse of the distance in km the volume
    // reaches, z its slices, w 1 when the view applies it
    aerial: vec4f,
    // Environment: x its intensity, y and z the cosine and sine of its yaw, w 1 when the view is
    // lit by an environment
    environment: vec4f,
    // x: tile records of the shadow atlas the view samples, 0 without spot shadows, y: width of
    // the tent filter in texels
    spot_config: vec4u,
    // x: depth bias, y: normal offset at grazing light, both in texels of a tile
    spot_bias: vec4f,
    // Light cookie of the first directional light, see cookie.wgsl: x one over the world units
    // its texture repeats over, y the height of its plane, z its threshold, w its softness
    cookie: vec4f,
    // x, y: its offset in world units, wrapped to the units its texture repeats over, z: its
    // strength, w: the density of its clouds
    cookie_offset: vec4f,
    // Local X and Y axes of the light in world space, of the light projection
    cookie_x: vec4f,
    cookie_y: vec4f,
    // x: 1 when the view applies the cookie, y: its projection, 0 plane, 1 light and 2 the
    // clouds of a CloudLayer, z: per window of the clouds it reads a byte, finest in the lowest,
    // of its layer in the low 4 bits and the halvings of its texels from the finest in the high
    // 4, w: those windows
    cookie_config: vec4u,
    // Per window of the clouds, with c the coordinate of the finest scaled to it: xy what c adds
    // to give its coordinate, zw what c adds to give the place in the window, 0 to 1
    cookie_levels: array<vec4f, 4>,
    // Inverse of view_proj, clip space of the target to world
    inv_view_proj: mat4x4f,
    // Per planar reflection slot (gpu_planar.c): x its distortion, y, z the share of the width
    // and height of the reflection array its image covers, w the mips of the array; all zero for
    // a slot without an image
    planar: array<vec4f, 2>,
    // Rows of the transform of the instance of the shape of each slot, three per slot
    planar_owner: array<vec4f, 6>,
    // Page slot plus one of the instance of the shape of each slot, 0 for none
    planar_slots: vec4u,
    // The field of WaterRipples of the scene of the view (gpu_ripples.c), see mesh.wgsl:
    // the world XZ of the corner of its window (a.xy), 1 / the world units of a cell (a.z), the
    // strength of its normals (a.w), the world Y of its Water (b.x), the height above or below it
    // within which a fragment takes the field (b.y), the cells over which the normals fade out
    // at the border (b.z), the resolution (c.x), the texel of the window corner (c.yz) and 1 for
    // a field (c.w), 0 for a view without one, whose fragments never read the heights
    ripple_a: vec4f,
    ripple_b: vec4f,
    ripple_c: vec4u,
    // The spectrum of WaterSpectrum of the scene of the view (gpu_spectrum.c), see
    // mesh.wgsl: the world XZ offset fragments add to their world XZ to sample its tiles
    // (spectrum_a.xy), the weight of the normal map over it (spectrum_a.z), the scale that brings
    // its heights to about -1..1 (spectrum_a.w), one over the world units of the tile of each
    // cascade (spectrum_b.xyz) and the cascades (spectrum_c.x), 0 for a view without one, whose
    // fragments never sample it
    spectrum_a: vec4f,
    spectrum_b: vec4f,
    spectrum_c: vec4u,
    // The render origin as box_gpu_origin_split packs it:
    // its whole world units (xyz) and the rest of a unit of each (w), see render_origin.wgsl
    origin: vec4i,
    // view_proj of the previous frame the view rendered, see temporal.wgsl; view_proj itself
    // when the history is not valid
    prev_view_proj: mat4x4f,
    // x: frames rendered since the last reset of the history, y: 1 when the history is valid,
    // z, w: unused
    temporal: vec4u,
    // Integrated froxel grid of the fog volumes of the view, which blended draws look up
    // (fog_blend.wgsl): x, y the share of the grid the render size covers across and down, z its
    // slices, w 1 when the view has fog volumes and 0 when not
    fog_grid: vec4f,
    // x: view depth of the near plane of the grid, y: of its far end, z: 1 for an orthographic
    // camera, w: unused
    fog_range: vec4f,
    // How its 2D shapes show their colors (shape2d.wgsl): x the exposure scale of the view, y
    // its tone map operator (tonemap_curve.wgsl), z 1 when the view scales or tone maps its
    // image, so a 2D color is a display value taken back to HDR, and 0 when it is HDR as it is
    display: vec4f,
    // World plane on whose negative side the sea does not draw in sectors, all zero for none:
    // the opening between an indoor sector and the outdoors the eye stands in, facing the outdoors
    water_clip: vec4f,
    // Dot with a world position gives the view depth the shadows fade and end by (shadow_params),
    // in the camera the view culls with
    shadow_plane: vec4f,
    // Ground map of the scene of the view (gpu_ground.c), see mesh_layers.wgsl: local x and z of
    // its first texel, meters between texels and texels along an edge, 0 without one
    ground: vec4f,
    // x: local height of world height 0, the ground outside the ground map; y, z, w: unused
    ground_plane: vec4f,
    // Its near clip in framebuffer space: dot with a fragment position is negative on the side the
    // view does not draw, all zero for none
    cut: vec4f,
    // The same within spill_rect (left, top, right, bottom), where a body passes the warp
    spill_cut: vec4f,
    spill_rect: vec4f,
    height_fog: HeightFog,
};

// Whether a fragment lies on the side of the near clip of the view it does not draw.
fn view_cut(pos: vec4f) -> bool {
    let r = view.spill_rect;
    let spills = all(pos.xy >= r.xy) && all(pos.xy < r.zw);
    return dot(select(view.cut, view.spill_cut, spills), vec4f(pos.xyz, 1.0)) < 0.0;
}

// World position of a uv of the image, (0, 0) at its top left, at a clip depth.
fn view_world(uv: vec2f, depth: f32) -> vec3f {
    let p = view.inv_view_proj * vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0);
    return p.xyz / p.w;
}
