// Shadow pass: draws the shadow casters of a view into one cascade of its shadow map, depth
// only.
#ifdef BOX_SHADOW_CLIP_DISTANCES
enable clip_distances;
#endif

#include "include/instance.wgsl"
#include "include/material.wgsl"
#include "include/blend.wgsl"
#include "include/wind.wgsl"
#include "include/skin.wgsl"
#include "include/draw_range.wgsl"
#include "include/impostor_card.wgsl"
#include "include/octant.wgsl"
#include "include/place_local.wgsl"
#include "include/fullscreen_triangle.wgsl"
#include "include/receivers.wgsl"
#include "include/pool_vertex.wgsl"

// The casters of a WindSway material move by the Wind (MeshShader.wind) as the mesh shaders move
// them, set per pipeline for the batches whose shapes have one (caster_wind).
override material_wind: bool = false;

// The casters of the batch have a DrawRange (box_render_batch_t.range), set per pipeline of the
// cascades: the vertex stages pass the dither code the cull pass of the view packed above the
// slot of the caster (range_of), and the fragment stages discard the texels the dither drops, so
// the shadow fades with the shape.
override draw_range: bool = false;

// Uniforms of a cascade, a spot light tile or an octant of a point light tile.
struct Cascade {
    // World to clip space of a cascade or a spot light tile
    matrix: mat4x4f,
    // A point light tile: xyz the world position of the light, w the octant, 0 to 7
    light: vec4f,
    // A point light tile: x the near plane, y the far plane
    planes: vec4f,
    // The render origin as box_gpu_origin_split packs it
    // (render_origin.wgsl)
    origin: vec4i,
};

@group(0) @binding(0) var<uniform> cascade: Cascade;
@group(0) @binding(4) var<storage, read> cut_data: array<vec4f>;
#include "include/cutout.wgsl"
@group(1) @binding(0) var<storage, read> transforms: array<InstanceTransform>;
@group(1) @binding(1) var<storage, read> surface_assets: array<vec4f>;

fn mesh_vec(i: u32) -> vec4u {
    return bitcast<vec4u>(surface_assets[i]);
}

@group(1) @binding(2) var<storage, read> shadings: array<MeshShading>;
@group(1) @binding(3) var<storage, read> surfaces: array<SurfaceData>;
@group(1) @binding(4) var<storage, read> materials: array<Material>;
// Transforms relative to the texture frame, read by MappingFrame materials only: the frame pages
// have the stream, the other pages bind one zero record.
@group(1) @binding(5) var<storage, read> frames: array<InstanceTransform>;

@group(2) @binding(0) var albedo_map: texture_2d<f32>;
// The depth atlas of the impostor cards (fs_impostor only), at the binding of the ORM map
@group(2) @binding(2) var orm_map: texture_2d<f32>;
@group(2) @binding(4) var material_sampler: sampler;

// The blend group of an alpha tested caster with a TextureBlend (fs_cutout_blend and
// fs_point_cutout_blend only): the albedo of each layer as a slice of an array, the mask, the
// uniforms and the heights, at the bindings mesh.wgsl has them.
@group(2) @binding(5) var blend_albedo: texture_2d_array<f32>;
@group(2) @binding(8) var blend_mask: texture_2d<f32>;
@group(2) @binding(9) var<uniform> blending: BlendUniforms;
@group(2) @binding(10) var blend_heights: texture_2d_array<f32>;

// The UV of a vertex, or for a MappingObject, MappingWorld or MappingFrame material (mapped 1 plus
// its blend) the offset of its projection, with the object (world, frame) position and normal
// mapping_uv projects, as mesh.wgsl has them.
// reveal is the reveal edge of a VertexReveal material read from the per vertex data of the
// _data entry points (reveal_edge), REVEAL_NONE without one or without data.
struct CasterOut {
    @builtin(position) pos: vec4f,
    @location(0) uv: vec2f,
    @location(1) @interpolate(flat) alpha: f32,
    @location(2) @interpolate(flat) cutoff: f32,
    @location(3) @interpolate(flat) mapped: f32,
    @location(4) object: vec4f,
    @location(5) object_normal: vec3f,
    @location(8) reveal: f32,
    @location(9) cut_world_position: vec3f,
    @location(10) @interpolate(flat) cut: u32,
    // Dither code of the DrawRange of the caster with draw_range, 0 without
    @location(7) @interpolate(flat) range: u32,
};

// A vertex of a caster in an octant of a point light tile, with the 3 half space distances of
// the octant.
struct PointOut {
    @builtin(position) pos: vec4f,
    @location(0) uv: vec2f,
    @location(1) @interpolate(flat) alpha: f32,
    @location(2) @interpolate(flat) cutoff: f32,
    @location(3) @interpolate(flat) mapped: f32,
    @location(4) object: vec4f,
    @location(5) object_normal: vec3f,
    @location(8) reveal: f32,
    @location(9) cut_world_position: vec3f,
    @location(10) @interpolate(flat) cut: u32,
#ifdef BOX_SHADOW_CLIP_DISTANCES
    @builtin(clip_distances) clip: array<f32, 3>,
#else
    @location(6) clip: vec3f,
#endif
    // 0: a point light tile draws its casters whole
    @location(7) @interpolate(flat) range: u32,
};

struct ShadowOut {
    @builtin(position) pos: vec4f,
    // Dither code of the DrawRange of the caster with draw_range, 0 without
    @location(0) @interpolate(flat) range: u32,
};

struct PointShadowOut {
    @builtin(position) pos: vec4f,
#ifdef BOX_SHADOW_CLIP_DISTANCES
    @builtin(clip_distances) clip: array<f32, 3>,
#else
    @location(6) clip: vec3f,
#endif
};

// A world position of a vertex of a caster moved by the WindSway of its material with
// BOX_WIND, as place_wind of place.wgsl moves it; the position otherwise.
fn caster_wind(slot: u32, world: vec3f, model: mat4x4f) -> vec3f {
    var result = world;
    if (material_wind) {
        let m = material_fetch(shadings[slot].material & 0xFFFFFFu);
        if (wind_sways(m)) {
            result = world + wind_move(world, model, m, render_origin(cascade.origin)).offset;
        }
    }
    return result;
}

fn caster_world_mesh(slot: u32, vertex: vec3f) -> vec3f {
    let model = instance_model(transforms[slot], cascade.origin);
    return caster_wind(slot, (model * vec4f(vertex, 1.0)).xyz, model);
}

// World position of a vertex of a caster; sets surface_data. A plain mesh page binds one zero
// record as its surface stream, so a slot past it leaves surface_data zero (the plain mesh path).
fn caster_world(v: VertexIn) -> vec3f {
    let slot = slot_of(v.slot);
    surface_asset_base = v.draw.x;
    if (slot < arrayLength(&surfaces)) {
        surface_data = surfaces[slot];
    }
    let model = instance_model(transforms[slot], cascade.origin);
    let position = place_local(v.position, vec3f(0.0, 1.0, 0.0)).position;
    return caster_wind(slot, (model * vec4f(position, 1.0)).xyz, model);
}

// Dither code of the DrawRange of a caster from its visible slot, 0 without draw_range. The
// casters of a tile have none: its cull group has no camera.
fn caster_range(slot: u32) -> u32 {
    return select(0u, range_of(slot), draw_range);
}

// Discard a texel the dither of the DrawRange of its caster drops, with draw_range.
fn caster_dither(range: u32, pos: vec4f) {
    if (draw_range && !range_keeps(range, pos.xy)) {
        discard;
    }
}

// Position of a vertex of a caster in the clip space of the cascade.
fn caster_position(v: VertexIn) -> vec4f {
    return cascade.matrix * vec4f(caster_world(v), 1.0);
}

// Clip position of a world position in the octant of the uniforms (octant_project).
fn octant_position(world: vec3f) -> vec4f {
    return octant_project(world - cascade.light.xyz, octant_signs(u32(cascade.light.w)),
        cascade.planes.xy);
}

// Distances of a world position to the 3 half spaces of the octant of the uniforms, all non
// negative inside it.
fn octant_distances(world: vec3f) -> vec3f {
    return octant_signs(u32(cascade.light.w)) * (world - cascade.light.xyz);
}

@vertex fn vs_clear(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    return fullscreen(index).pos;
}

// Where a layer of the shadow map reads the cache of the static casters of its cascade
// (box_gpu_shadow_restore_t).
struct Restore {
    // x, y: texel of the cache that holds texel 0, 0 of the layer, z: layer of the cache, w: edge
    // of a layer in texels.
    texels: vec4u,
    // x: depth of the layer per depth of the cache, y: depth of the layer at depth 0 of the cache.
    depth: vec2f,
    // First word of the receiver mask of the cascade in restore_receivers plus one, 0 for none.
    mask: u32,
    pad: u32,
};

@group(0) @binding(1) var<uniform> restore: Restore;
@group(0) @binding(2) var restore_cache: texture_depth_2d_array;
@group(0) @binding(3) var restore_receivers: texture_2d<u32>;

// Tiles of a layer along each axis a restore by the receiver mask draws, an instance each: a tile
// covers RECEIVER_TEXELS / RESTORE_TILES texels of the mask on each axis, a byte of a word of each
// of its rows.
const RESTORE_TILES: u32 = 32u;

// The corners of the two triangles of a tile.
const RESTORE_CORNERS = array<vec2f, 6>(vec2f(0.0, 0.0), vec2f(1.0, 0.0), vec2f(0.0, 1.0),
    vec2f(0.0, 1.0), vec2f(1.0, 0.0), vec2f(1.0, 1.0));

// The layer whole for an instance past the tiles, else a tile of the layer: its two triangles
// when the receiver mask of the cascade marks one of its texels, a point outside the layer when
// no surface the view draws reads it.
@vertex fn vs_restore(@builtin(vertex_index) index: u32,
    @builtin(instance_index) tile: u32) -> @builtin(position) vec4f {
    if (tile >= RESTORE_TILES * RESTORE_TILES) {
        return fullscreen(index).pos;
    }

    let t = vec2u(tile % RESTORE_TILES, tile / RESTORE_TILES);
    let rows = RECEIVER_TEXELS / RESTORE_TILES;
    var marked = 0u;
    for (var r = 0u; r < rows; r++) {
        let word = restore.mask - 1u + (t.y * rows + r) * RECEIVER_ROW + t.x * rows / 32u;
        let bits = textureLoad(restore_receivers,
            vec2u(word % RECEIVER_STRIDE, word / RECEIVER_STRIDE), 0).x;
        marked |= (bits >> ((t.x * rows) % 32u)) & ((1u << rows) - 1u);
    }

    var result = vec4f(2.0, 2.0, 0.0, 1.0);
    if (marked != 0u) {
        let corner = (vec2f(t) + RESTORE_CORNERS[index]) / f32(RESTORE_TILES);
        result = vec4f(corner * 2.0 - 1.0, 0.0, 1.0);
    }

    return result;
}

// The depth of the cache at a texel of the layer, the texels of the window wrapping around the
// edges of the cache, in the depth range of the layer: past its far plane at 0, nearer the light
// than its near plane at 1.
@fragment fn fs_restore(@builtin(position) pos: vec4f) -> @builtin(frag_depth) f32 {
    let n = restore.texels.w;
    let t = (vec2u(pos.xy) + restore.texels.xy) % vec2u(n);
    let depth = textureLoad(restore_cache, t, restore.texels.z, 0);
    return clamp(depth * restore.depth.x + restore.depth.y, 0.0, 1.0);
}

// The alpha test attributes of a vertex, with the UV transformed as vs of mesh.wgsl does. Reads
// surface_data, so the position comes first.
fn cutout_attributes(v: VertexIn, o: ptr<function, CasterOut>) {
    let shading = shadings[slot_of(v.slot)];
    let material = material_fetch(shading.material & 0xFFFFFFu);
    (*o).uv = v.uv * material.uv.xy + material.uv.zw;
    if (surface_data.p[0].x == 7.0 && v.uv.x >= 2.0 &&
        !(v.normal.x == 0.0 && v.normal.z == 0.0 && v.normal.y != 0.0)) {
        (*o).uv.x -= 2.0 * material.uv.x;
    }
    if (material_mapped(material) && !material_world(material) &&
        !material_fit_uv(material) && surface_data.p[0].x == 1.0) {
        (*o).uv = surface_sweep_lengths(v.uv, vertex_local(v)) / material.mapping_size *
            material.uv.xy + material.uv.zw;
    }
    (*o).mapped = 0.0;
    (*o).object = vec4f(0.0);
    (*o).object_normal = vec3f(0.0);
    if (material_fit_uv(material)) {
        (*o).uv = mapping_fit_uv(material, v.uv, v.normal);
    } else if (material_fit_faces(material)) {
        (*o).uv = mapping_fit_faces(material, v.position, v.normal, v.uv,
            cutout_scale(slot_of(v.slot),
                instance_model(transforms[slot_of(v.slot)], cascade.origin)));
    } else if (material_mapped(material) &&
        (surface_data.p[0].x == 0.0 || surface_data.p[0].x == 6.0)) {
        cutout_mapping(v, material, v.position, v.normal, o);
    } else if (material_frame(material)) {
        let local = place_local(v.position, v.normal);
        cutout_mapping(v, material, local.position, local.normal, o);
    }
    (*o).alpha = shading.alpha;
    (*o).cutoff = material.cutoff;
    (*o).reveal = REVEAL_NONE;
}

// Scale of the instance of a slot for a mapped material: the lengths of the columns of its frame
// record when it is under a texture frame, else of its model matrix.
fn cutout_scale(slot: u32, model: mat4x4f) -> vec3f {
    var scaled = model;
    if (slot < arrayLength(&frames)) {
        scaled = instance_frame(frames[slot], model, cascade.origin);
    }
    return vec3f(length(scaled[0].xyz), length(scaled[1].xyz), length(scaled[2].xyz));
}

// position and normal: the object position and normal of the vertex.
fn cutout_mapping(v: VertexIn, material: Material, position: vec3f, normal: vec3f,
    o: ptr<function, CasterOut>) {
    let model = instance_model(transforms[slot_of(v.slot)], cascade.origin);
    let c0 = model[0].xyz;
    let c1 = model[1].xyz;
    let c2 = model[2].xyz;
    let scale = cutout_scale(slot_of(v.slot), model);
    (*o).mapped = 1.0 + material_blend(material);
    (*o).uv = mapping_offset(material);
    (*o).object = mapping_object(material, position, scale);
    if (material_fit(material)) {
        (*o).mapped = 1.0;
        (*o).uv = material.uv.zw;
        (*o).object = mapping_fit(material, position, scale);
    }
    (*o).object_normal = normal;
    if (material_world(material)) {
        let flip = select(1.0, -1.0, dot(c0, cross(c1, c2)) < 0.0);
        (*o).object = mapping_world(material, (model * vec4f(position, 1.0)).xyz,
            render_origin(cascade.origin));
        (*o).object_normal = mat3x3f(cross(c1, c2), cross(c2, c0), cross(c0, c1)) *
            normal * flip;
    } else if (material_frame(material)) {
        var relative = model;
        var framed = false;
        if (slot_of(v.slot) < arrayLength(&frames)) {
            relative = instance_frame(frames[slot_of(v.slot)], model, cascade.origin);
            framed = instance_framed(frames[slot_of(v.slot)], transforms[slot_of(v.slot)]);
        }
        let f = mapping_frame(material, relative, position, normal);
        (*o).object = f.object;
        if (!framed) {
            (*o).object += mapping_origin(material,
                render_origin(cascade.origin));
        }
        (*o).object_normal = f.normal;
    }
}

fn cutout_attributes_mesh(v: VertexIn, o: ptr<function, CasterOut>) {
    let shading = shadings[slot_of(v.slot)];
    let material = material_fetch(shading.material & 0xFFFFFFu);
    (*o).uv = v.uv * material.uv.xy + material.uv.zw;
    (*o).mapped = 0.0;
    (*o).object = vec4f(0.0);
    (*o).object_normal = vec3f(0.0);
    if (material_fit_uv(material)) {
        (*o).uv = mapping_fit_uv(material, v.uv, v.normal);
    } else if (material_fit_faces(material)) {
        (*o).uv = mapping_fit_faces(material, v.position, v.normal, v.uv,
            cutout_scale(slot_of(v.slot),
                instance_model(transforms[slot_of(v.slot)], cascade.origin)));
    } else if (material_mapped(material)) {
        cutout_mapping(v, material, v.position, v.normal, o);
    }
    (*o).alpha = shading.alpha;
    (*o).cutoff = material.cutoff;
    (*o).reveal = REVEAL_NONE;
}

@vertex fn vs(v: VertexIn) -> ShadowOut {
    return ShadowOut(cascade.matrix * vec4f(caster_world_mesh(slot_of(v.slot), v.position), 1.0),
        caster_range(v.slot));
}

@vertex fn vs_surface(v: VertexIn) -> ShadowOut {
    return ShadowOut(caster_position(v), caster_range(v.slot));
}

fn caster_cutout(v: VertexIn) -> CasterOut {
    var o: CasterOut;
    o.range = caster_range(v.slot);
    o.pos = cascade.matrix * vec4f(caster_world_mesh(slot_of(v.slot), v.position), 1.0);
    o.cut_world_position = caster_world_mesh(slot_of(v.slot),v.position);
    o.cut = u32(transforms[slot_of(v.slot)].cell.w) >> 1u;
    cutout_attributes_mesh(v, &o);
    return o;
}

fn caster_cutout_surface(v: VertexIn) -> CasterOut {
    var o: CasterOut;
    o.range = caster_range(v.slot);
    o.pos = caster_position(v);
    o.cut_world_position = caster_world(v);
    o.cut = u32(transforms[slot_of(v.slot)].cell.w) >> 1u;
    cutout_attributes(v, &o);
    return o;
}

// Reveal edge of a vertex of an alpha tested caster with per vertex data (reveal_edge).
fn caster_reveal(v: VertexIn, d: VertexData) -> f32 {
    return reveal_edge(material_fetch(shadings[slot_of(v.slot)].material & 0xFFFFFFu), d.data0,
        d.data1);
}

// Make the bones and weights of a vertex of a caster with per vertex data and the clock of the
// frame available to skin_vertex, for the casters of a Skin.
fn caster_skin_data(d: VertexData) {
    skin_vertex_data(d.data0, d.data1, vec4f(materials[0].motion[2].zw, materials[0].motion[3].xy));
}

// The plain swaying casters with per vertex data (box_gpu_vertex_data), which a WindSway with
// pivots reads.
@vertex fn vs_data(v: VertexIn, d: VertexData) -> ShadowOut {
    wind_vertex_data(d.data0, d.data2, d.data3);
    return ShadowOut(cascade.matrix * vec4f(caster_world_mesh(slot_of(v.slot), v.position), 1.0),
        caster_range(v.slot));
}

@vertex fn vs_surface_data(v: VertexIn, d: VertexData) -> ShadowOut {
    wind_vertex_data(d.data0, d.data2, d.data3);
    caster_skin_data(d);
    return ShadowOut(caster_position(v), caster_range(v.slot));
}

@vertex fn vs_cutout(v: VertexIn) -> CasterOut {
    return caster_cutout(v);
}

@vertex fn vs_cutout_surface(v: VertexIn) -> CasterOut {
    return caster_cutout_surface(v);
}

// The alpha tested casters with per vertex data (box_gpu_vertex_data), which a VertexReveal
// hides parts of.
@vertex fn vs_cutout_data(v: VertexIn, d: VertexData) -> CasterOut {
    wind_vertex_data(d.data0, d.data2, d.data3);
    var o = caster_cutout(v);
    o.reveal = caster_reveal(v, d);
    return o;
}

@vertex fn vs_cutout_surface_data(v: VertexIn, d: VertexData) -> CasterOut {
    wind_vertex_data(d.data0, d.data2, d.data3);
    caster_skin_data(d);
    var o = caster_cutout_surface(v);
    o.reveal = caster_reveal(v, d);
    return o;
}

// The pooled draws of the plain casters and parametric surfaces (pool_vertex.wgsl), with and
// without per vertex data.
@vertex fn vs_pool(p: PooledIn) -> ShadowOut {
    let v = pooled_vertex(p, pooled_index(p));
    return ShadowOut(cascade.matrix * vec4f(caster_world_mesh(slot_of(v.slot), v.position), 1.0),
        caster_range(v.slot));
}

@vertex fn vs_pool_data(p: PooledIn) -> ShadowOut {
    let index = pooled_index(p);
    let v = pooled_vertex(p, index);
    let d = pooled_data(p, index);
    wind_vertex_data(d.data0, d.data2, d.data3);
    return ShadowOut(cascade.matrix * vec4f(caster_world_mesh(slot_of(v.slot), v.position), 1.0),
        caster_range(v.slot));
}

@vertex fn vs_cutout_pool(p: PooledIn) -> CasterOut {
    return caster_cutout(pooled_vertex(p, pooled_index(p)));
}

@vertex fn vs_pool_surface(p: PooledIn) -> ShadowOut {
    let v = pooled_vertex(p, pooled_index(p));
    return ShadowOut(caster_position(v), caster_range(v.slot));
}

@vertex fn vs_pool_surface_data(p: PooledIn) -> ShadowOut {
    let index = pooled_index(p);
    let v = pooled_vertex(p, index);
    let d = pooled_data(p, index);
    wind_vertex_data(d.data0, d.data2, d.data3);
    caster_skin_data(d);
    return ShadowOut(caster_position(v), caster_range(v.slot));
}

@vertex fn vs_cutout_pool_surface(p: PooledIn) -> CasterOut {
    return caster_cutout_surface(pooled_vertex(p, pooled_index(p)));
}

@vertex fn vs_cutout_pool_surface_data(p: PooledIn) -> CasterOut {
    let index = pooled_index(p);
    let v = pooled_vertex(p, index);
    let d = pooled_data(p, index);
    wind_vertex_data(d.data0, d.data2, d.data3);
    caster_skin_data(d);
    var o = caster_cutout_surface(v);
    o.reveal = caster_reveal(v, d);
    return o;
}

@vertex fn vs_cutout_pool_data(p: PooledIn) -> CasterOut {
    let index = pooled_index(p);
    let v = pooled_vertex(p, index);
    let d = pooled_data(p, index);
    wind_vertex_data(d.data0, d.data2, d.data3);
    var o = caster_cutout(v);
    o.reveal = caster_reveal(v, d);
    return o;
}

// Discard where the alpha times the albedo alpha of the batch is below the cutoff: at the
// interpolated UV, or projected for a projected mapping (mapped not 0),
// blended over the three axes with a blend (mapped above 1), as mapping_alpha makes it.
fn cutout_test(uv: vec2f, alpha: f32, cutoff: f32, mapped: f32, object: vec4f,
    object_normal: vec3f) {
    if (alpha * mapping_alpha(albedo_map, material_sampler, uv, mapped, object, object_normal) <
        cutoff) {
        discard;
    }
}

// Discard where a VertexReveal hides the caster, as the alpha tested mesh pipelines do.
fn reveal_test(reveal: f32, pixel: vec2f) {
    if (!revealed(reveal, pixel)) {
        discard;
    }
}

@fragment fn fs() {
}

// fs of the casters with a DrawRange (draw_range).
@fragment fn fs_range(f: ShadowOut) {
    caster_dither(f.range, f.pos);
}

@fragment fn fs_cutout(f: CasterOut) {
    if (cut_discard(f.cut,cut_world(f.cut_world_position,cascade.origin))) { discard; }
    reveal_test(f.reveal, f.pos.xy);
    caster_dither(f.range, f.pos);
    cutout_test(f.uv, f.alpha, f.cutoff, f.mapped, f.object, f.object_normal);
}

// Discard as cutout_test does, with the weighted alpha of the layers of a TextureBlend in place
// of the albedo alpha of the batch.
fn cutout_test_blend(uv: vec2f, alpha: f32, cutoff: f32, mapped: f32, object: vec4f,
    object_normal: vec3f) {
    if (alpha * blend_alpha(blend_albedo, blend_mask, blend_heights, material_sampler, blending,
        uv, mapped, object, object_normal) < cutoff)
    {
        discard;
    }
}

@fragment fn fs_cutout_blend(f: CasterOut) {
    if (cut_discard(f.cut,cut_world(f.cut_world_position,cascade.origin))) { discard; }
    reveal_test(f.reveal, f.pos.xy);
    caster_dither(f.range, f.pos);
    cutout_test_blend(f.uv, f.alpha, f.cutoff, f.mapped, f.object, f.object_normal);
}

#ifdef BOX_SHADOW_CLIP_DISTANCES
fn octant_clip(world: vec3f) -> array<f32, 3> {
    let d = octant_distances(world);
    return array<f32, 3>(d.x, d.y, d.z);
}
#else
fn octant_clip(world: vec3f) -> vec3f {
    return octant_distances(world);
}
#endif

fn point_out(world: vec3f, c: CasterOut) -> PointOut {
    var o: PointOut;
    o.pos = octant_position(world);
    o.uv = c.uv;
    o.alpha = c.alpha;
    o.cutoff = c.cutoff;
    o.mapped = c.mapped;
    o.object = c.object;
    o.object_normal = c.object_normal;
    o.reveal = c.reveal;
    o.cut = c.cut;
    o.cut_world_position = world;
    o.range = 0u;
    o.clip = octant_clip(world);
    return o;
}

@vertex fn vs_point(v: VertexIn) -> PointShadowOut {
    let world = caster_world_mesh(slot_of(v.slot), v.position);
    return PointShadowOut(octant_position(world), octant_clip(world));
}

@vertex fn vs_point_surface(v: VertexIn) -> PointShadowOut {
    let world = caster_world(v);
    return PointShadowOut(octant_position(world), octant_clip(world));
}

fn point_cutout(v: VertexIn) -> PointOut {
    let world = caster_world_mesh(slot_of(v.slot), v.position);
    var c: CasterOut;
    cutout_attributes_mesh(v, &c);
    c.cut = u32(transforms[slot_of(v.slot)].cell.w) >> 1u;
    return point_out(world, c);
}

fn point_cutout_surface(v: VertexIn) -> PointOut {
    let world = caster_world(v);
    var c: CasterOut;
    cutout_attributes(v, &c);
    c.cut = u32(transforms[slot_of(v.slot)].cell.w) >> 1u;
    return point_out(world, c);
}

@vertex fn vs_point_data(v: VertexIn, d: VertexData) -> PointShadowOut {
    wind_vertex_data(d.data0, d.data2, d.data3);
    let world = caster_world_mesh(slot_of(v.slot), v.position);
    return PointShadowOut(octant_position(world), octant_clip(world));
}

@vertex fn vs_point_surface_data(v: VertexIn, d: VertexData) -> PointShadowOut {
    wind_vertex_data(d.data0, d.data2, d.data3);
    caster_skin_data(d);
    let world = caster_world(v);
    return PointShadowOut(octant_position(world), octant_clip(world));
}

@vertex fn vs_point_cutout(v: VertexIn) -> PointOut {
    return point_cutout(v);
}

@vertex fn vs_point_cutout_surface(v: VertexIn) -> PointOut {
    return point_cutout_surface(v);
}

@vertex fn vs_point_cutout_data(v: VertexIn, d: VertexData) -> PointOut {
    wind_vertex_data(d.data0, d.data2, d.data3);
    var o = point_cutout(v);
    o.reveal = caster_reveal(v, d);
    return o;
}

@vertex fn vs_point_cutout_surface_data(v: VertexIn, d: VertexData) -> PointOut {
    wind_vertex_data(d.data0, d.data2, d.data3);
    caster_skin_data(d);
    var o = point_cutout_surface(v);
    o.reveal = caster_reveal(v, d);
    return o;
}

#ifdef BOX_SHADOW_CLIP_DISTANCES
// The clip distances already kept the fragment to its octant.
@fragment fn fs_point_cutout(f: CasterOut) {
    if (cut_discard(f.cut,cut_world(f.cut_world_position,cascade.origin))) { discard; }
    reveal_test(f.reveal, f.pos.xy);
    cutout_test(f.uv, f.alpha, f.cutoff, f.mapped, f.object, f.object_normal);
}

@fragment fn fs_point_cutout_blend(f: CasterOut) {
    if (cut_discard(f.cut,cut_world(f.cut_world_position,cascade.origin))) { discard; }
    reveal_test(f.reveal, f.pos.xy);
    cutout_test_blend(f.uv, f.alpha, f.cutoff, f.mapped, f.object, f.object_normal);
}
#else
// Discard a fragment outside the octant of its draw, which core WebGPU cannot clip.
fn octant_discard(clip: vec3f) {
    if (any(clip < vec3f(0.0))) {
        discard;
    }
}

@fragment fn fs_point(f: PointShadowOut) {
    octant_discard(f.clip);
}

@fragment fn fs_point_cutout(f: PointOut) {
    if (cut_discard(f.cut,cut_world(f.cut_world_position,cascade.origin))) { discard; }
    reveal_test(f.reveal, f.pos.xy);
    cutout_test(f.uv, f.alpha, f.cutoff, f.mapped, f.object, f.object_normal);
    octant_discard(f.clip);
}

@fragment fn fs_point_cutout_blend(f: PointOut) {
    if (cut_discard(f.cut,cut_world(f.cut_world_position,cascade.origin))) { discard; }
    reveal_test(f.reveal, f.pos.xy);
    cutout_test_blend(f.uv, f.alpha, f.cutoff, f.mapped, f.object, f.object_normal);
    octant_discard(f.clip);
}
#endif

// An impostor card in a cascade or a spot light tile (box_render_batch_t.impostor): the card
// faces the light and shows the view of the atlases nearest the direction toward the light,
// alpha tested, at the depth of the depth atlas. The image coordinates of the view are affine
// across the card; the rest is the same for the whole card.
struct ImpostorCasterOut {
    @builtin(position) pos: vec4f,
    @location(0) plane: vec2f,
    // x the packed cell of the view, y the views per axis, 1 << 16 for a hemisphere grid, z the
    // dither code of the DrawRange with draw_range
    @location(1) @interpolate(flat) cell: vec4u,
    // xyz the direction toward the light in the frame of the root, w the half size of the card
    @location(2) @interpolate(flat) eye: vec4f,
    // xyz the center of the sphere in the frame of the root, w its radius over the half size
    @location(3) @interpolate(flat) center: vec4f,
    @location(4) @interpolate(flat) row0: vec4f,
    @location(5) @interpolate(flat) row1: vec4f,
    @location(6) @interpolate(flat) row2: vec4f,
};

// Direction toward the light at a world position: the gradient of the depth of the cascade or
// tile there, which grows toward the light.
fn impostor_light_direction(world: vec4f) -> vec3f {
    let m = cascade.matrix;
    let c = m * world;
    let row2 = vec3f(m[0].z, m[1].z, m[2].z);
    let row3 = vec3f(m[0].w, m[1].w, m[2].w);
    return row2 * c.w - row3 * c.z;
}

@vertex fn vs_impostor(v: VertexIn, d: VertexData) -> ImpostorCasterOut {
    let slot = slot_of(v.slot);
    let rows = instance_rows(transforms[slot], cascade.origin);
    let model = rows_model(rows);
    let grid = impostor_grid(d);
    let center = model * vec4f(grid.center, 1.0);
    let e = impostor_local_direction(model, impostor_light_direction(center), grid.hemisphere);
    let q = impostor_corner(e, v.uv, grid.half, abs(v.position - grid.center));
    let cell = impostor_nearest(grid.frames, grid.hemisphere, e);
    let dir = impostor_frame_direction(grid.frames, grid.hemisphere, impostor_unpack(cell));
    var o: ImpostorCasterOut;
    o.pos = cascade.matrix * (model * vec4f(grid.center + q, 1.0));
    o.plane = impostor_plane(q, e, dir, grid.half);
    o.cell = vec4u(cell, grid.frames | select(0u, 1u << 16u, grid.hemisphere),
        caster_range(v.slot), 0u);
    o.eye = vec4f(e, grid.half);
    o.center = vec4f(grid.center, grid.ratio);
    o.row0 = rows[0];
    o.row1 = rows[1];
    o.row2 = rows[2];
    return o;
}

@fragment fn fs_impostor(f: ImpostorCasterOut) -> @builtin(frag_depth) f32 {
    let frames = f.cell.y & 0xFFFFu;
    let hemisphere = (f.cell.y >> 16u) != 0u;
    let half = f.eye.w;
    let res = f32(textureDimensions(albedo_map).x) / f32(frames);
    let lod = impostor_lod(f.plane, res);
    caster_dither(f.cell.z, f.pos);
    let cell = impostor_unpack(f.cell.x);
    let d = impostor_frame_direction(frames, hemisphere, cell);
    let first = textureSampleLevel(orm_map, material_sampler, impostor_uv(frames, cell, f.plane),
        lod).r;
    let a = impostor_parallax(f.plane, f.eye.xyz, d, impostor_height(first, half, f.center.w),
        half);
    let uv = impostor_uv(frames, cell, a);
    let alpha = textureSampleLevel(albedo_map, material_sampler, uv, lod).a;
    let depth = textureSampleLevel(orm_map, material_sampler, uv, lod).r;
    if (alpha < IMPOSTOR_CUTOFF || any(abs(a) > vec2f(1.0))) {
        discard;
    }

    let axes = impostor_axes(d);
    let point = f.center.xyz + (axes[0] * a.x + axes[1] * a.y) * half +
        d * impostor_height(depth, half, f.center.w);
    let model = impostor_model(f.row0, f.row1, f.row2);
    let clip = cascade.matrix * (model * vec4f(point, 1.0));
    return clip.z / clip.w;
}
