// Bindings, vertex stage and depth only entry points shared by the mesh shaders: the modules of
// mesh.wgsl and terrain.wgsl. They share the pipeline layouts of the forward pass and the
// features below, set per module by the defines of the lighting features of its Scene and of
// the features of its MeshShader or terrain shader: a module with a feature off is compiled
// without that code.
#pragma once

#ifndef BOX_TERRAIN
#ifndef BOX_SURFACES
#define BOX_NO_SURFACES
#endif
#endif
#ifndef BOX_WIND
#define BOX_NO_WIND
#endif
#ifndef BOX_REFLECTIONS
#define BOX_NO_REFLECTIONS
#endif
#ifndef BOX_ENVIRONMENT
#define BOX_NO_ENVIRONMENT
#endif
#ifndef BOX_WATER
#define BOX_NO_WATER
#endif
#ifndef BOX_DIFFUSE_TRANSMISSION
#define BOX_NO_DIFFUSE_TRANSMISSION
#endif
#define BOX_NO_SHADOW_POINT
#ifdef BOX_CLEAR_COAT
#define BOX_VO_LAYERS
#endif
#ifdef BOX_ANISOTROPY
#define BOX_VO_LAYERS
#endif
#ifndef BOX_DRAW_RANGE
#define BOX_NO_DRAW_RANGE
#endif
#ifndef BOX_CUTOUT
#define BOX_NO_REVEAL
#endif
#ifndef BOX_VERTEX_DATA
#define BOX_NO_VERTEX_DATA
#endif
#ifndef BOX_FRESNEL
#define BOX_NO_FRESNEL
#endif
#ifndef BOX_TERRAIN
#ifndef BOX_TRIPLANAR
#define BOX_NO_TRIPLANAR
#ifndef BOX_TEXTURE_LAYERS
#ifndef BOX_TEXTURE_BLEND
#define BOX_NO_PROJECTION
#endif
#endif
#endif
#endif
#ifdef BOX_DEPTH_ONLY
#define BOX_DEPTH_PASS
#endif
#ifdef BOX_TERRAIN
#define BOX_DEPTH_PASS
#endif
#ifdef BOX_FRESNEL
#define BOX_VO_FRESNEL
#endif
#ifdef BOX_DIFFUSE_TRANSMISSION
#define BOX_VO_MEDIUM
#endif
#ifdef BOX_TRIPLANAR
#ifndef BOX_VO_MEDIUM
#define BOX_VO_MEDIUM
#endif
#endif
#ifdef BOX_TRANSMISSIVE
#define BOX_VO_FLAT4
#ifndef BOX_VO_MEDIUM
#define BOX_VO_MEDIUM
#endif
#ifndef BOX_BLENDED
#define BOX_BLENDED
#endif
#endif
#ifdef BOX_WATER
#ifndef BOX_VO_FRESNEL
#define BOX_VO_FRESNEL
#endif
#endif
#include "instance.wgsl"
#include "material.wgsl"
#include "view.wgsl"
#ifndef BOX_DEPTH_ONLY
#include "lights.wgsl"
#include "attenuation.wgsl"
#include "shadow.wgsl"
#ifdef BOX_PUNCTUAL_SHADOWS
#include "spot_shadow.wgsl"
#include "point_shadow.wgsl"
#endif
#ifdef BOX_COOKIES
#include "cookie.wgsl"
#endif
#ifdef BOX_WATER
#include "cookie.wgsl"
#endif
#ifdef BOX_ENVIRONMENT
#include "ambient.wgsl"
#endif
#ifdef BOX_BAKED
#include "probes.wgsl"
#endif
#ifdef BOX_REFLECTIONS
#include "sh.wgsl"
#endif
#ifdef BOX_AERIAL
#include "aerial.wgsl"
#endif
#ifdef BOX_BLENDED
#include "aerial.wgsl"
#include "fog_blend.wgsl"
#endif
#include "height_fog.wgsl"
#ifdef BOX_PLANET_LIGHT
#include "planet_light.wgsl"
#endif
#include "sectors.wgsl"
#endif
#include "draw_range.wgsl"

const MIN_ROUGHNESS: f32 = 0.045;

@group(0) @binding(0) var<uniform> view: View;
#ifndef BOX_DEPTH_ONLY
@group(0) @binding(1) var<storage, read> lights: array<Light>;
@group(0) @binding(2) var<storage, read> clusters: array<u32>;
#endif

@group(1) @binding(0) var albedo_map: texture_2d<f32>;
@group(1) @binding(1) var emissive_map: texture_2d<f32>;
@group(1) @binding(2) var orm_map: texture_2d<f32>;
@group(1) @binding(3) var normal_map: texture_2d<f32>;
@group(1) @binding(4) var material_sampler: sampler;

#ifndef BOX_DEPTH_ONLY
#ifdef BOX_REFLECTIONS
// Reflection probes of the scene in blend order (box_render_reflection_probe_t), the cubemap
// array with a slot per probe, mip k of N prefiltered for the perceptual roughness k / (N - 1)
// (bake_sh.wgsl), and the L2 SH irradiance of each slot, as a probe of the volume holds it.
@group(0) @binding(5) var<storage, read> reflection_probes: array<ReflectionProbe>;
@group(0) @binding(6) var reflection_cubes: texture_cube_array<f32>;
@group(0) @binding(8) var<storage, read> reflection_sh: array<vec4f>;
#endif

// The clamping trilinear sampler of the reflection cubemaps, the environment, the planar
// reflection images and the opaque snapshot.
@group(0) @binding(7) var reflection_sampler: sampler;

#ifdef BOX_ENVIRONMENT
// Environment of the view (LightSettings.environment): a cubemap whose mip k of N is
// prefiltered for the perceptual roughness k / (N - 1), as a reflection probe slot, and its L2
// SH irradiance (ambient.wgsl). Views without one bind the black reflection slot and a zero SH,
// and their view.environment.w is 0.
@group(0) @binding(12) var environment_cube: texture_cube<f32>;
#endif

// Ambient occlusion of the view (Gtao) at its working resolution: the AO term and the view depth
// of each working pixel as two halfs, upsampled by view_occlusion; a view without Gtao, and the
// probe and reflection captures, bind one texel with an AO of 1.
@group(0) @binding(14) var gtao_image: texture_2d<u32>;
#endif

#ifdef BOX_CUTOUT
@group(0) @binding(11) var<storage, read> cut_data: array<vec4f>;
#include "cutout.wgsl"
#endif
@group(2) @binding(0) var<storage, read> transforms: array<InstanceTransform>;
#ifndef BOX_NO_SURFACES
@group(2) @binding(1) var<storage, read> surface_assets: array<vec4f>;

fn mesh_vec(i: u32) -> vec4u {
    return bitcast<vec4u>(surface_assets[i]);
}
#else
// The page of the mesh pool, which a pooled draw pulls its vertices from (pool_vertex.wgsl).
@group(2) @binding(1) var<storage, read> mesh_vecs: array<vec4u>;

fn mesh_vec(i: u32) -> vec4u {
    return mesh_vecs[i];
}
#endif
#include "pool_vertex.wgsl"
@group(2) @binding(2) var<storage, read> shadings: array<MeshShading>;
#ifndef BOX_NO_SURFACES
@group(2) @binding(3) var<storage, read> surfaces: array<SurfaceData>;
#endif
@group(2) @binding(4) var<storage, read> materials: array<Material>;
// Transforms relative to the texture frame, read by MappingFrame materials only: the frame
// pages have the stream, the other pages bind one zero record.
@group(2) @binding(5) var<storage, read> frames: array<InstanceTransform>;

#ifdef BOX_BAKED
// Texels per edge of the octahedral distance map of a probe.
const VISIBILITY_SIZE: i32 = 8;

// Offset along the normal of the point whose visibility from a probe is tested, in spacings.
const VISIBILITY_BIAS: f32 = 0.25;

// Smallest variance of the distance in a direction, in square spacings.
const VISIBILITY_VARIANCE: f32 = 0.001;

// Share of the weight of the probes around a point that the ambient makes up for when the
// probes the point sees carry less.
const VISIBILITY_FALLBACK: f32 = 0.1;
#endif

#ifndef BOX_DEPTH_ONLY
// Weight left over by the reflection probes of a fragment below which the next ones are
// skipped.
const REFLECTION_EPSILON: f32 = 1e-3;

// Range of the scale the irradiance grid normalizes the radiance of a reflection probe by: down
// to black for a fragment the grid sees no light at, up to twice as bright for one that is lit
// more than the capture point of the probe.
const REFLECTION_NORMALIZE_MIN: f32 = 0.0;
const REFLECTION_NORMALIZE_MAX: f32 = 2.0;
#endif

#include "place.wgsl"
#include "math.wgsl"

#ifndef BOX_DEPTH_ONLY
struct VertexOut {
    @builtin(position) @invariant pos: vec4f,
    @location(0) world: vec3f,
    @location(1) normal: vec3f,
    @location(2) color: vec4f,
    @location(3) @interpolate(flat) flat0: vec4u,
    @location(4) @interpolate(flat) flat1: vec4u,
    @location(5) uv: vec4f,
#ifdef BOX_VO_MEDIUM
    @location(6) @interpolate(flat) flat2: vec4u,
    @location(7) @interpolate(flat) flat3: vec4u,
#endif
    // xyz the projected position of a mapped material (VertexShading.object), w its projection
    // data; of a material with the UVs of the mesh (mapped 0) w is the occlusion of the indirect
    // light of a VertexOcclusion (vo_occlusion), 1 without one or without data.
    @location(11) object: vec4f,
    // xyz the normal mapping_uv projects (VertexShading.object_normal); w the reveal edge of a
    // VertexReveal material of a mesh with per vertex data, passed on by the _data vertex
    // stages (reveal_edge), REVEAL_NONE without one or without data.
    @location(14) object_normal: vec4f,
#ifdef BOX_TEXTURE_SCROLL
    // Wrapped TextureScroll.normal_velocity offset of the material, added to the UVs of the
    // normal map only (normal_uv), 0 without BOX_TEXTURE_SCROLL; z the bits of the cut
    // (vertex_cut) with BOX_CUTOUT and without BOX_PARALLAX, as a Water that scrolls has no inter
    // stage variable left
    @location(15) @interpolate(flat) normal_offset: vec3f,
#endif
#ifdef BOX_PARALLAX
    // ParallaxOcclusion depth (0 without one), steps and fade distance of the material
    @location(10) @interpolate(flat) parallax: vec4f,
#else
#ifdef BOX_CUTOUT
#ifndef BOX_TEXTURE_SCROLL
    @location(10) @interpolate(flat) cut: u32,
#endif
#endif
#endif
#ifdef BOX_VO_FRESNEL
    // Fresnel strength, power, bias and opacity of the material, 0 without one or without
    // BOX_FRESNEL. Of a Water pipeline (water), which ignores Fresnel, the offset of the
    // water frame of the WaterCaustics of the material, 1 over their scale and their phase
    // (vo_water_caustics).
    @location(12) @interpolate(flat) fresnel: vec4f,
    // Fresnel color of the material in linear light as unorm16: r | g << 16, b. Of a Water
    // pipeline (water), which ignores Fresnel, x is the set of the WaterWaves of the material in
    // the wave table in its low 7 bits, 0 for none (vo_water_waves), 1 in bit 7 with a
    // WaterSpectrum (vo_water_spectrum), and its Water.scatter_color
    // display encoded above it (vo_water); y the strength and depth of its WaterCaustics
    // (pack2x16float), 0 for none (vo_water_caustics).
    @location(13) @interpolate(flat) fresnel_color: vec2u,
#endif
#ifdef BOX_VO_FLAT4
    // Water foam width (its sign bit the WATER_FOAM_TEXTURE flag), ripple and foam scale
    // (pack2x16float) and ripple offset of a Water pipeline (water), which reuses flat2 (the
    // colors, the absorption in their top bytes), flat3.zw, flat1.zw and flat0.w (the flow
    // mapping, vo_water_flow) and the high half of flat1.x (the scatter, in place of the
    // thickness of a diffuse transmission) for the other Water fields, and the low half of flat1.y
    // (the blur of a diffuse transmission) and bits 1..15 of flat0.w for its shore waves
    // (vo_water_shore): Water ignores Transmission, and the fragment stage cannot read the
    // material table. Of the other
    // BOX_DISTORTION pipelines, the Distortion of the material (vo_distortion).
    @location(8) @interpolate(flat) flat4: vec4u,
#endif
    // Bits 0..1: planar reflection slot of the view plus one whose image the instance shows, 0
    // for none or without BOX_PLANAR (planar_owner). Bits 2..9: the planet light slot of the
    // instance, 0 for none or without BOX_PLANET_LIGHT. Bits 10..18: the dither code of the
    // DrawRange of the instance with draw_range (range_code), 0 without. Bits 19..30: the owner
    // code of its batch when one sector owns it, 0 otherwise, and bit 31 whether that is a body that
    // passes doorways (vertex_owner_out). One varying, as the fragment stage has no inter stage
    // variable left.
    @location(9) @interpolate(flat) planar: u32,
};
#endif

// Slot of the material table of an instance, below the planet light slot of its shading.
fn shading_material(s: MeshShading) -> u32 {
    return s.material & 0xFFFFFFu;
}

// Planet light slot of an instance (box_render_mesh_shading_t), 0 for none.
fn shading_planet(s: MeshShading) -> u32 {
    return s.material >> 24u;
}

// A placed vertex of an instance moved by the WindSway of its material with BOX_WIND; the
// vertex as it was placed otherwise, or when its material does not sway.
fn placed_wind(v: VertexIn, p: Placed) -> Placed {
    var result = p;
#ifdef BOX_WIND
    let m = material_fetch(shading_material(shadings[slot_of(v.slot)]));
    if (wind_sways(m)) {
        result = place_wind(p, m);
    }
#endif
    return result;
}

#ifndef BOX_DEPTH_ONLY
// Make the sun of the planet of a fragment light it, with BOX_PLANET_LIGHT.
fn planet_fragment(f: VertexOut) {
#ifdef BOX_PLANET_LIGHT
    fragment_planet = (f.planar >> 2u) & 0xFFu;
#endif
}

// Discard a fragment the dither of the DrawRange of its instance drops, with draw_range.
fn range_fragment(f: VertexOut) {
#ifdef BOX_DRAW_RANGE
    if (!range_keeps((f.planar >> 10u) & 0x1FFu, f.pos.xy)) {
        discard;
    }
#endif
}
#endif

// Dither code of the DrawRange of an instance from its visible slot; 0 without draw_range.
fn vertex_range(slot: u32) -> u32 {
#ifdef BOX_DRAW_RANGE
    return range_of(slot);
#else
    return 0u;
#endif
}

#ifndef BOX_DEPTH_ONLY
// UVs of the normal map of a fragment: the UVs moved by the TextureScroll.normal_velocity offset
// with BOX_TEXTURE_SCROLL, else the UVs.
fn normal_uv(f: VertexOut, uv: vec2f) -> vec2f {
#ifdef BOX_TEXTURE_SCROLL
    return uv + f.normal_offset.xy;
#else
    return uv;
#endif
}

// TextureScroll.normal_velocity offset of the normal map of a fragment, 0 without one.
fn vo_normal_offset(f: VertexOut) -> vec2f {
#ifdef BOX_TEXTURE_SCROLL
    return f.normal_offset.xy;
#else
    return vec2f(0.0);
#endif
}

#ifdef BOX_WATER
// The Water fields of the material of a fragment of a Water pipeline, the others zero but the
// scatter words (water_scatter_color, water_scatter) and the shore words (water_shore_phase,
// water_shore_reach).
fn vo_water(f: VertexOut) -> Material {
    var m: Material;
    m.water_shallow = f.flat2.x & 0xFFFFFFu;
    m.water_deep = f.flat2.y & 0xFFFFFFu;
    m.water_foam = f.flat2.z & 0xFFFFFFu;
    m.water_flags = (f.flat4.x >> 31u) | ((f.flat2.x >> 24u) << 8u) |
        ((f.flat2.y >> 24u) << 16u) | ((f.flat2.z >> 24u) << 24u);
    m.water_depth = bitcast<f32>(f.flat2.w);
    m.water_visibility = bitcast<f32>(f.flat3.z);
    m.water_refraction = bitcast<f32>(f.flat3.w);
    m.water_foam_width = bitcast<f32>(f.flat4.x & 0x7FFFFFFFu);
    m.water_ripple_scale = unpack2x16float(f.flat4.y).x;
    m.water_foam_scale = unpack2x16float(f.flat4.y).y;
    m.water_ripple_offset = bitcast<vec2f>(f.flat4.zw);
    m.sheen = f.fresnel_color.x >> 8u;
    m.diffuse_transmission = bitcast<u32>(unpack2x16float(f.flat1.x).y);
    m.thickness = f32((f.flat0.w >> 1u) & WATER_SHORE_PHASE_MAX) / f32(WATER_SHORE_PHASE_MAX);
    m.diffuse_blur = unpack2x16float(f.flat1.y).x;
    return m;
}

// Largest phase of the shore waves of a Water in bits 1..15 of flat0.w, which is a phase of 1.
const WATER_SHORE_PHASE_MAX: u32 = 0x7FFFu;

// The flow mapping of the textures of the material of a fragment of a Water pipeline
// (WaterFlow.textures): its WaterFlow velocity in world X and Z, the phase of the flow mapping
// (0..1 over WATER_FLOW_PERIOD seconds) and whether its textures flow; all 0 without.
struct WaterFlowOut {
    velocity: vec2f,
    phase: f32,
    on: bool,
};

fn vo_water_flow(f: VertexOut) -> WaterFlowOut {
    return WaterFlowOut(bitcast<vec2f>(f.flat1.zw), f32(f.flat0.w >> 16u) / 65535.0,
        (f.flat0.w & WATER_FLOW_TEXTURES) != 0u);
}

// Set of the WaterWaves of the material of a fragment of a Water pipeline in the wave table, 0
// for none.
fn vo_water_waves(f: VertexOut) -> u32 {
    return f.fresnel_color.x & WATER_WAVES_MASK;
}

// Whether the material of a fragment of a Water pipeline has a WaterSpectrum, whose slopes it
// takes from the spectrum of the view (BOX_RENDER_WATER_FLOW_SPECTRUM).
fn vo_water_spectrum(f: VertexOut) -> bool {
    return (f.fresnel_color.x & 0x80u) != 0u;
}
#endif

#ifdef BOX_DISTORTION
// The Distortion of the material of a fragment of a BOX_DISTORTION pipeline: strength,
// the factors that turn object.xyz into noise coordinates (x for its x and z, y for its y),
// phase and the DISTORTION_* flags, 0 without one.
struct DistortionOut {
    strength: f32,
    frequency: vec2f,
    phase: f32,
    flags: u32,
};

fn vo_distortion(f: VertexOut) -> DistortionOut {
    return DistortionOut(bitcast<f32>(f.flat4.x), unpack2x16float(f.flat4.y),
        bitcast<f32>(f.flat4.z), f.flat4.w);
}
#endif

fn vo_emissive(f: VertexOut) -> vec3f {
    return vec3f(unpack2x16float(f.flat0.x), unpack2x16float(f.flat0.y).x);
}

fn vo_model_scale(f: VertexOut) -> vec3f {
    return vec3f(unpack2x16float(f.flat0.y).y, unpack2x16float(f.flat0.z));
}

#ifdef BOX_SHEEN
fn vo_sheen(f: VertexOut) -> vec4f {
    let sheen = unpack4x8unorm(f.flat0.w);
    return vec4f(srgb_decode(sheen.rgb), sheen.a);
}
#endif

fn vo_scalars(f: VertexOut) -> vec4f {
    return vec4f(unpack2x16float(f.flat1.x), unpack2x16float(f.flat1.y));
}

// The mapped scalar of the triangles that show the constants of their material without its
// textures, as back faces do: the shapes without textures of the rig of a Skin
// (vertex_skin_shade).
const MAPPED_PLAIN: f32 = -1.0;

// The texture coordinates of a fragment: its position on the target over the size of the view
// for MappingScreen, the projection of a mapped material, else its interpolated UVs.
fn vo_uv(f: VertexOut) -> vec2f {
    var uv = f.uv.xy;
    if (vo_scalars(f).w == MAPPED_SCREEN) {
        uv = f.pos.xy * view.viewport.zw;
    } else if (vo_scalars(f).w != 0.0) {
        uv = mapping_uv(f.object, f.object_normal.xyz, f.uv.xy);
    }
    return uv;
}

// A MappingScreen fragment of a view that renders into the texture of a Surface: it shows its
// material without its textures.
fn vo_screen_fill(f: VertexOut) -> bool {
    return vo_scalars(f).w == MAPPED_SCREEN && view.reflection.w != 0u;
}

// Whether a fragment shows the textures of its material.
fn vo_textured(f: VertexOut) -> bool {
    return vo_scalars(f).w >= 0.0;
}

// The occlusion of the indirect light by the per vertex data of a VertexOcclusion material, in
// object.w of a material with the UVs of the mesh (vertex_occlusion_out); 1 for a mapped one.
fn vo_occlusion(f: VertexOut) -> f32 {
    return select(1.0, clamp(f.object.w, 0.0, 1.0), vo_scalars(f).w == 0.0);
}

#ifdef BOX_VO_LAYERS
fn vo_layers(f: VertexOut) -> vec4f {
    return vec4f(unpack2x16unorm(f.flat1.z), unpack2x16unorm(f.flat1.w));
}
#endif

#ifdef BOX_VO_MEDIUM
fn vo_diffuse_transmission(f: VertexOut) -> vec4f {
    let d = unpack4x8unorm(f.flat2.x);
    return vec4f(srgb_decode(d.rgb), d.a);
}

fn vo_attenuation(f: VertexOut) -> vec3f {
    return srgb_decode(unpack4x8unorm(f.flat2.y).rgb);
}

fn vo_transmission(f: VertexOut) -> vec4f {
    return bitcast<vec4f>(vec4u(f.flat2.zw, f.flat3.zw));
}

fn vo_rotation(f: VertexOut) -> vec4f {
    return vec4f(unpack2x16snorm(f.flat3.x), unpack2x16snorm(f.flat3.y));
}
#endif
#endif

// A MappingObject or MappingWorld material on a plain mesh or a BeveledPrism, or a MappingFrame
// material on any mesh, sets mapped to 1 plus its blend, uv to the offset of its projection and
// object and object_normal to what mapping_uv projects in the fragment stage. A parametric
// surface keeps its own UVs otherwise.
struct VertexShading {
    color: vec4f,
    material: vec2f,
    uv: vec2f,
    mapped: f32,
    object: vec4f,
    object_normal: vec3f,
    rotation: vec4f,
};

// The mapped scalar of a MappingScreen material: not 0, so the UVs are not the mesh's, and not
// above 1, so there is no triplanar blend.
const MAPPED_SCREEN: f32 = 0.5;

fn vertex_base(v: VertexIn, shading: MeshShading, material: Material) -> VertexShading {
    var o: VertexShading;
    let tint = select(mesh_shading_tint(shading), vec4f(0.0, 0.0, 0.0, 1.0),
        view.reflection.y != 0u);
    o.color = vec4f(material_color(material, tint), shading.alpha);
    o.material = vec2f(material.metallic, material.roughness);
    o.uv = v.uv * material.uv.xy + material.uv.zw;
    o.mapped = select(0.0, MAPPED_SCREEN, material_screen(material));
    o.object = vec4f(0.0, 0.0, 0.0, 1.0);
    o.object_normal = vec3f(0.0);
    o.rotation = vec4f(0.0, 0.0, 0.0, 1.0);
    return o;
}

// Transform of the instance of a slot relative to its texture frame, for a MappingFrame
// material; the model matrix for a slot past the frame stream of its page.
fn frame_model(slot: u32, model: mat4x4f) -> mat4x4f {
    var result = model;
    if (slot < arrayLength(&frames)) {
        result = instance_frame(frames[slot], model, view.origin);
    }
    return result;
}

// Whether the instance of a slot is under a texture frame, for a MappingFrame material: else it
// projects from its world position, as MappingWorld does.
fn frame_placed(slot: u32) -> bool {
    var result = false;
    if (slot < arrayLength(&frames)) {
        result = instance_framed(frames[slot], transforms[slot]);
    }
    return result;
}

// Scale of the instance of a slot for a MappingObject material: the lengths of the columns of its
// frame record when it is under a texture frame (the model matrix over the uniform world scale
// of the frame), else scale, the lengths of the model matrix columns.
fn object_scale(slot: u32, model: mat4x4f, scale: vec3f) -> vec3f {
    var result = scale;
    if (slot < arrayLength(&frames)) {
        let relative = instance_frame(frames[slot], model, view.origin);
        result = vec3f(length(relative[0].xyz), length(relative[1].xyz),
            length(relative[2].xyz));
    }
    return result;
}

fn vertex_mapping(o: ptr<function, VertexShading>, v: VertexIn, material: Material, p: Placed,
    scale: vec3f, normal: vec3f) {
    let blend = material_blend(material);
    (*o).mapped = 1.0 + blend;
    (*o).uv = mapping_offset(material);
    if (material_world(material)) {
        (*o).object = mapping_world(material, p.world.xyz,
            render_origin(view.origin));
        (*o).object_normal = normal;
    } else if (material_frame(material)) {
        let relative = frame_model(slot_of(v.slot), p.model);
        let f = mapping_frame(material, relative, p.local, p.normal);
        (*o).object = f.object;
        if (!frame_placed(slot_of(v.slot))) {
            (*o).object += mapping_origin(material,
                render_origin(view.origin));
        }
        (*o).object_normal = f.normal;
#ifdef BOX_TRIPLANAR
        if (blend > 0.0) {
            (*o).rotation = mapping_frame_rotation(p.model, relative);
        }
#endif
    } else {
        (*o).object = mapping_object(material, v.position,
            object_scale(slot_of(v.slot), p.model, scale));
        if (material_fit(material)) {
            (*o).mapped = 1.0;
            (*o).uv = material.uv.zw;
            (*o).object = mapping_fit(material, v.position,
                object_scale(slot_of(v.slot), p.model, scale));
        }
        (*o).object_normal = v.normal;
#ifdef BOX_TRIPLANAR
        if (blend > 0.0) {
            (*o).rotation = mapping_rotation(p.model[0].xyz, p.model[1].xyz, p.model[2].xyz);
        }
#endif
    }
}

// p: the placed vertex; scale: the lengths of the model matrix columns of the instance; normal:
// the world normal of the vertex.
fn vertex_shading(v: VertexIn, shading: MeshShading, material: Material, p: Placed, scale: vec3f,
    normal: vec3f) -> VertexShading {
    var o = vertex_base(v, shading, material);
    if (material_fit_uv(material)) {
        o.uv = mapping_fit_uv(material, v.uv, v.normal);
    } else if (material_fit_faces(material)) {
        o.uv = mapping_fit_faces(material, v.position, v.normal, v.uv,
            object_scale(slot_of(v.slot), p.model, scale));
    } else if (material_mapped(material)) {
        vertex_mapping(&o, v, material, p, scale, normal);
    }
    return o;
}

#ifndef BOX_NO_SURFACES
fn vertex_shading_surface(v: VertexIn, shading: MeshShading, material: Material, p: Placed,
    scale: vec3f, normal: vec3f) -> VertexShading {
    var o = vertex_base(v, shading, material);
    if (material_fit_uv(material)) {
        o.uv = mapping_fit_uv(material, v.uv, v.normal);
    } else if (material_fit_faces(material)) {
        o.uv = mapping_fit_faces(material, v.position, v.normal, v.uv,
            object_scale(slot_of(v.slot), p.model, scale));
    } else if (material_mapped(material) && (surface_data.p[0].x == 0.0 ||
        surface_data.p[0].x == 6.0 || surface_data.p[0].x == TERRAIN_SURFACE ||
        material_frame(material))) {
        vertex_mapping(&o, v, material, p, scale, normal);
    }
    if (material_mapped(material) && !material_world(material) && !material_frame(material) &&
        !material_fit_uv(material) && surface_data.p[0].x == 1.0) {
        o.uv = surface_sweep_lengths(v.uv, vertex_local(v)) / material.mapping_size *
            material.uv.xy + material.uv.zw;
    }
    if (surface_data.p[0].x != 0.0) {
        var region = i32(v.position.z);
        if (surface_data.p[0].x == 7.0) {
            // The caps are the only vertices with a vertical normal without a horizontal
            // part: the rims of a Bevel keep one up to the cap (box_profile_region)
            region = select(0, 1, v.uv.x >= 2.0);
            if (v.normal.x == 0.0 && v.normal.z == 0.0 && v.normal.y != 0.0) {
                region = 2;
            } else if (region == 1 && o.mapped == 0.0) {
                o.uv.x -= 2.0 * material.uv.x;
            }
        }
        var material_region = 2;
        if (surface_data.p[0].x >= 1.0 && surface_data.p[0].x <= 6.0) {
            // A parametric surface is baked with the material region of each vertex
            let vertex = vertex_local(v);
            material_region = i32(surface_assets[surface_asset_base + vertex / 4u][vertex % 4u]);
        } else if (region == 0 || region == 1) {
            material_region = region;
        } else if (region == 2 || region == 3 || region == 8 || region == 9) {
            material_region = 3;
        }
        let packed = bitcast<u32>(surface_data.p[21][material_region]);
        if ((packed & 0x80000000u) != 0u) {
            let tint = unpack4x8unorm(bitcast<u32>(surface_data.p[20][material_region]));
            o.color *= vec4f(srgb_decode(tint.rgb), tint.a);
            o.material = vec2f(f32((packed >> 16u) & 32767u) / 32767.0,
                f32(packed & 65535u) / 65535.0);
        }
    }
    return o;
}
#endif

struct ModelFrame {
    normal: vec3f,
    scale: vec3f,
};

fn model_frame(p: Placed) -> ModelFrame {
    let c0 = p.model[0].xyz;
    let c1 = p.model[1].xyz;
    let c2 = p.model[2].xyz;
    let cofactor = mat3x3f(cross(c1, c2), cross(c2, c0), cross(c0, c1));
    let flip = select(1.0, -1.0, dot(c0, cross(c1, c2)) < 0.0);
    let scale = vec3f(length(c0), length(c1), length(c2));
    var normal = cofactor * p.normal * flip;
#ifdef BOX_WIND
    // The normal of a branch turned about its pivot, then of a surface moved sideways by an
    // offset that grows along world Y
    normal = quat_rotate(p.turn, normal);
    normal.y -= dot(p.slope, normal);
#endif
    return ModelFrame(normal, scale);
}

fn vertex_scalars(material: Material, mapped: f32) -> vec2u {
    return vec2u(pack2x16float(vec2f(material.cutoff, material.thickness)),
        pack2x16float(vec2f(material.diffuse_blur, mapped)));
}

#ifndef BOX_DEPTH_ONLY
#ifdef BOX_DISTORTION
// The Distortion of a BOX_DISTORTION pipeline: its noise follows the object position
// times the scale of the instance (world units that move and rotate with the shape) in object,
// which the fragment stage reads only for a projected mapping. A projected mapping keeps its
// object, the position in its projection space over the mapping size, times the uv scale on
// each axis (mapping_object): the frequency takes them out again.
fn vertex_distortion(o: ptr<function, VertexOut>, p: Placed, material: Material,
    frame: ModelFrame, mapped: f32) {
    var k = vec2f(material.distortion_frequency);
    if (mapped == 0.0) {
        (*o).object = vec4f(p.local * frame.scale, 1.0);
    } else {
        let uv = select(material.uv.xy, vec2f(1.0), material.uv.xy == vec2f(0.0));
        k = material.distortion_frequency * material.mapping_size / uv;
    }
    (*o).flat4 = vec4u(bitcast<u32>(material.distortion_strength), pack2x16float(k),
        bitcast<u32>(material.distortion_phase), material.distortion_flags);
}
#endif

fn vertex_out(p: Placed, material: Material, frame: ModelFrame, s: VertexShading)
    -> VertexOut
{
    var o: VertexOut;
    o.pos = p.pos;
    o.world = p.world.xyz;
    o.normal = frame.normal;
    o.color = s.color;
    o.flat0 = vec4u(pack2x16float(material.emissive.xy),
        pack2x16float(vec2f(material.emissive.z, frame.scale.x)),
        pack2x16float(frame.scale.yz), 0u);
#ifdef BOX_SHEEN
    o.flat0.w = material.sheen;
#endif
    o.flat1 = vec4u(vertex_scalars(material, s.mapped), 0u, 0u);
#ifdef BOX_CLEAR_COAT
    o.flat1.z = material.clear_coat;
#endif
#ifdef BOX_ANISOTROPY
    o.flat1.w = material.anisotropy;
#endif
#ifdef BOX_VO_MEDIUM
    o.flat2 = vec4u(material.diffuse_transmission, material.attenuation_color,
        bitcast<u32>(material.transmission_factor), bitcast<u32>(material.ior));
    o.flat3 = vec4u(pack2x16snorm(s.rotation.xy), pack2x16snorm(s.rotation.zw),
        bitcast<u32>(material.thickness_factor), bitcast<u32>(material.attenuation_distance));
#endif
    o.object = s.object;
    o.object_normal = vec4f(s.object_normal, REVEAL_NONE);
    o.uv = vec4f(s.uv, s.material);
#ifdef BOX_TEXTURE_SCROLL
    o.normal_offset = vec3f(material.normal_offset, 0.0);
#endif
#ifdef BOX_PARALLAX
    o.parallax = vec4f(material.parallax.xyz, 0.0);
#endif
#ifdef BOX_VO_FRESNEL
    o.fresnel = vec4f(0.0);
    o.fresnel_color = vec2u(0u);
#endif
#ifdef BOX_FRESNEL
    o.fresnel = vec4f(material.fresnel_strength, material.fresnel_power,
        material.fresnel_bias, material.fresnel_opacity);
    o.fresnel_color = material.fresnel_color;
#endif
#ifdef BOX_VO_FLAT4
    o.flat4 = vec4u(0u);
#endif
#ifdef BOX_WATER
    let absorption = material.water_flags >> 8u;
    o.flat2 = vec4u((material.water_shallow & 0xFFFFFFu) | (absorption << 24u),
        (material.water_deep & 0xFFFFFFu) | (((absorption >> 8u) & 0xFFu) << 24u),
        (material.water_foam & 0xFFFFFFu) | ((absorption >> 16u) << 24u),
        bitcast<u32>(material.water_depth));
    o.flat3.z = bitcast<u32>(material.water_visibility);
    o.flat3.w = bitcast<u32>(material.water_refraction);
    // Water ignores ClearCoat, SpecularAnisotropy and Sheen: their words hold the flow
    // mapping of its textures (vo_water_flow)
    o.flat1.z = bitcast<u32>(material.distortion_strength);
    o.flat1.w = bitcast<u32>(material.distortion_frequency);
    o.flat0.w = (material.distortion_flags & WATER_FLOW_TEXTURES) |
        (u32(round(saturate(water_shore_phase(material)) * f32(WATER_SHORE_PHASE_MAX))) <<
            1u) |
        (u32(round(saturate(material.distortion_phase) * 65535.0)) << 16u);
    // Water ignores DiffuseTransmission: the blur half holds the reach of its shore waves
    o.flat1.y = pack2x16float(vec2f(min(max(water_shore_reach(material), 0.0), 6e4),
        s.mapped));
    o.flat4 = vec4u((bitcast<u32>(material.water_foam_width) & 0x7FFFFFFFu) |
        ((material.water_flags & WATER_FOAM_TEXTURE) << 31u),
        pack2x16float(vec2f(material.water_ripple_scale, material.water_foam_scale)),
        bitcast<vec2u>(material.water_ripple_offset));
    // Water ignores DiffuseTransmission: the thickness half holds the scatter
    o.flat1.x = pack2x16float(vec2f(material.cutoff,
        min(max(water_scatter(material), 0.0), 6e4)));
    // The Fresnel words of a Water material hold its WaterCaustics, the waves its scatter
    // color, and bit 7 of the set of its waves whether it has a WaterSpectrum
    o.fresnel_color = vec2u(((material.water_flags >> WATER_WAVES_SHIFT) & WATER_WAVES_MASK) |
        select(0u, 0x80u, (material.distortion_flags & WATER_FLOW_SPECTRUM) != 0u) |
        ((water_scatter_color(material) & 0xFFFFFFu) << 8u),
        pack2x16float(vec2f(min(material.fresnel_strength, 1e4),
            min(material.fresnel_bias, 6e4))));
    o.fresnel = vec4f(bitcast<vec2f>(material.fresnel_color), material.fresnel_power,
        material.fresnel_opacity);
#endif
#ifdef BOX_DISTORTION
    if (material.distortion_flags != 0u) {
        vertex_distortion(&o, p, material, frame, s.mapped);
    }
#endif
    return o;
}
#endif

#ifdef BOX_DEPTH_PASS
// Depth prepass of a view through a warp, of what draws without a fragment stage in any other.
@fragment fn fs_cut(@builtin(position) pos: vec4f) {
    if (view_cut(pos)) {
        discard;
    }
}

// range: the dither code of the DrawRange of the instance with draw_range, 0 without.
struct DepthOut {
    @builtin(position) @invariant pos: vec4f,
    @location(0) @interpolate(flat) range: u32,
};

#ifdef BOX_CUTOUT
struct CutoutOut {
    @builtin(position) @invariant pos: vec4f,
    @location(0) uv: vec2f,
    @location(1) alpha: f32,
    @location(2) @interpolate(flat) scalars: vec2u,
    @location(3) object: vec4f,
    @location(4) object_normal: vec3f,
    @location(5) @interpolate(flat) range: u32,
    // Reveal edge of a VertexReveal material (reveal_edge), REVEAL_NONE without one or without
    // per vertex data
    @location(6) reveal: f32,
    @location(7) cut_world_position: vec3f,
    @location(8) @interpolate(flat) cut: u32,
};

fn cutout_out(p: Placed, material: Material, s: VertexShading, range: u32, slot: u32) -> CutoutOut {
    return CutoutOut(p.pos, s.uv, s.color.a,
        vertex_scalars(material, s.mapped), s.object, s.object_normal, range, REVEAL_NONE,
        p.world.xyz, u32(transforms[slot].cell.w) >> 1u);
}
#endif

fn depth_out(slot: u32, p: Placed) -> DepthOut {
    return DepthOut(p.pos, vertex_range(slot));
}

// Discard a prepass fragment the dither of the DrawRange of its instance drops, with
// draw_range.
fn range_discard(range: u32, pos: vec4f) {
#ifdef BOX_DRAW_RANGE
    if (!range_keeps(range, pos.xy)) {
        discard;
    }
#endif
}
#endif

#ifndef BOX_DEPTH_ONLY
#ifdef BOX_CUTOUT
// Whether the alpha test of the cutout entry points of the forward pass discards a fragment of
// an alpha: below the cutoff of its material or hidden by its VertexReveal.
fn vertex_cut(f: VertexOut) -> u32 {
#ifdef BOX_PARALLAX
    return bitcast<u32>(f.parallax.w);
#else
#ifdef BOX_TEXTURE_SCROLL
    return bitcast<u32>(f.normal_offset.z);
#else
    return f.cut;
#endif
#endif
}

fn cut_out(f: VertexOut, alpha: f32) -> bool {
    return cut_discard(vertex_cut(f),cut_world(f.world,view.origin)) || alpha < vo_scalars(f).x || !revealed(f.object_normal.w, f.pos.xy);
}
#endif
#endif

#ifdef BOX_DEPTH_PASS
#ifdef BOX_CUTOUT
// Whether the alpha test of the depth prepass discards a fragment of an alpha, as cut_out.
fn cut_out_depth(f: CutoutOut, alpha: f32) -> bool {
    return cut_discard(f.cut,cut_world(f.cut_world_position,view.origin)) || alpha < cutout_scalars(f).x || !revealed(f.reveal, f.pos.xy);
}

fn cutout_scalars(f: CutoutOut) -> vec4f {
    return vec4f(unpack2x16float(f.scalars.x), unpack2x16float(f.scalars.y));
}
#endif
#endif

#ifdef BOX_PLANAR
// Planar reflection slot plus one of the view whose plane an instance is the shape of, 0 for
// none: the slot of the instance in its page and its transform match those the view records
// for the slot. The views without planar reflections, and the reflections themselves, record
// none.
fn planar_owner(slot: u32) -> u32 {
    let rows = transforms[slot].rows;
    var result = 0u;
    for (var k = 0u; k < 2u; k++) {
        if (view.planar_slots[k] == slot + 1u && all(rows[0] == view.planar_owner[k * 3u]) &&
            all(rows[1] == view.planar_owner[k * 3u + 1u]) &&
            all(rows[2] == view.planar_owner[k * 3u + 2u]))
        {
            result = k + 1u;
        }
    }
    return result;
}
#endif

#ifndef BOX_DEPTH_ONLY
// Pass the dither code of the DrawRange of an instance with draw_range.
fn vertex_range_out(o: ptr<function, VertexOut>, v: VertexIn) {
    (*o).planar |= vertex_range(v.slot) << 10u;
}

// Pass the owner code of the batch of an instance when one sector owns it (1 < code < 4096), which
// shades its fragments wherever another sector shares its position (sector_fragment); 0 for the
// outdoors, a portal or no owner, whose fragments take their sector by position. Of a body that
// passes doorways its own sector, the first of the pair in one, with bit 12 (sector_fragment_owned).
fn vertex_owner_out(o: ptr<function, VertexOut>, v: VertexIn) {
    let actor = (v.draw.z & SECTOR_OWNER_ACTOR) != 0u;
    let owner = select(v.draw.z, v.draw.z & 0xFFFu, actor);
    if (owner > 1u && owner < 4096u) {
        (*o).planar |= (owner << 19u) | select(0u, 1u << 31u, actor);
    }
}
#endif

#ifndef BOX_DEPTH_ONLY
#ifndef BOX_TERRAIN
// The vertex of the forward pass: of a module with surfaces a parametric surface is placed
// (place), else a plain mesh (place_mesh).
fn mesh_vertex(v: VertexIn) -> VertexOut {
    let shading = shadings[slot_of(v.slot)];
    let material = material_fetch(shading_material(shading));
#ifdef BOX_SURFACES
    let p = placed_wind(v, place(v));
    let frame = model_frame(p);
    var o = vertex_out(p, material, frame,
        vertex_shading_surface(v, shading, material, p, frame.scale, frame.normal));
#else
    let p = placed_wind(v, place_mesh(v));
    let frame = model_frame(p);
    var o = vertex_out(p, material, frame,
        vertex_shading(v, shading, material, p, frame.scale, frame.normal));
#endif
#ifdef BOX_PLANAR
    o.planar = planar_owner(slot_of(v.slot));
#endif
#ifdef BOX_PLANET_LIGHT
    o.planar |= shading_planet(shading) << 2u;
#endif
#ifdef BOX_CUTOUT
#ifdef BOX_PARALLAX
    o.parallax.w = bitcast<f32>(u32(transforms[slot_of(v.slot)].cell.w) >> 1u);
#else
#ifdef BOX_TEXTURE_SCROLL
    o.normal_offset.z = bitcast<f32>(u32(transforms[slot_of(v.slot)].cell.w) >> 1u);
#else
    o.cut = u32(transforms[slot_of(v.slot)].cell.w) >> 1u;
#endif
#endif
#endif
    vertex_range_out(&o, v);
    vertex_owner_out(&o, v);
    return o;
}

#ifdef BOX_VERTEX_DATA
// Pass the occlusion of a VertexOcclusion material on in object.w of a vertex whose material
// takes the UVs of the mesh (vo_occlusion), where nothing else reads it.
fn vertex_occlusion_out(o: ptr<function, VertexOut>, material: Material, d: VertexData) {
    if (vo_scalars(*o).w == 0.0) {
        (*o).object.w = vertex_occlusion(material, d.data0, d.data1);
    }
}

#ifdef BOX_SURFACES
// The material of a vertex of a Skin, from its per vertex data: its linear color (data2.rgb)
// and roughness (data2.a) multiply those of the instance, its metallic (data3.x) adds to it.
// A vertex of a shape of the rig without textures (data3.y 0) shows none of the instance: its
// mapped scalar is MAPPED_PLAIN, which is flat, so it holds for its triangle (vo_textured).
fn vertex_skin_shade(o: ptr<function, VertexOut>, d: VertexData) {
    if (surface_data.p[0].x == SKIN_SURFACE) {
        (*o).color = vec4f((*o).color.rgb * d.data2.rgb, (*o).color.a);
        (*o).uv = vec4f((*o).uv.xy, clamp((*o).uv.z + d.data3.x, 0.0, 1.0),
            (*o).uv.w * d.data2.a);
        if (d.data3.y == 0.0) {
            let scalars = unpack2x16float((*o).flat1.y);
            (*o).flat1.y = pack2x16float(vec2f(scalars.x, MAPPED_PLAIN));
        }
    }
}
#endif
#endif

#ifndef BOX_IMPOSTORS
// The vertex stage of the forward pass. With per vertex data the reveal edge of the data is
// passed on in VertexOut.object_normal.w, the occlusion in object.w.
#ifdef BOX_VERTEX_DATA
@vertex fn vs(v: VertexIn, d: VertexData) -> VertexOut {
    return mesh_vertex_data(v, d);
}

fn mesh_vertex_data(v: VertexIn, d: VertexData) -> VertexOut {
    vertex_data(d);
    var o = mesh_vertex(v);
#ifdef BOX_SURFACES
    vertex_skin_shade(&o, d);
#endif
    let material = material_fetch(shading_material(shadings[slot_of(v.slot)]));
#ifdef BOX_CUTOUT
    o.object_normal.w = reveal_edge(material, d.data0, d.data1);
#endif
    vertex_occlusion_out(&o, material, d);
#ifdef BOX_VERTEX_COLORS
    o.color = vec4f(d.data0.rgb * d.data0.rgb, o.color.a);
#endif
    return o;
}
#else
@vertex fn vs(v: VertexIn) -> VertexOut {
    return mesh_vertex(v);
}
#endif

// The vertex stage of a pooled draw of the forward pass (pool_vertex.wgsl).
@vertex fn vs_pool(p: PooledIn) -> VertexOut {
    let index = pooled_index(p);
#ifdef BOX_VERTEX_DATA
    return mesh_vertex_data(pooled_vertex(p, index), pooled_data(p, index));
#else
    return mesh_vertex(pooled_vertex(p, index));
#endif
}
#endif
#endif
#endif

#ifdef BOX_VERTEX_DATA
// Make the per vertex data of a vertex available to the wind and, of a module with surfaces
// and wind, the bones and weights and the clock of the frame to skin_vertex, for the instances
// of a Skin.
fn vertex_data(d: VertexData) {
#ifdef BOX_WIND
    wind_vertex_data(d.data0, d.data2, d.data3);
#endif
#ifdef BOX_SURFACES
#ifdef BOX_WIND
    skin_vertex_data(d.data0, d.data1,
        vec4f(materials[0].motion[2].zw, materials[0].motion[3].xy));
#endif
#endif
}
#endif

#ifdef BOX_DEPTH_ONLY
#ifndef BOX_TERRAIN
#ifndef BOX_IMPOSTORS
#ifdef BOX_CUTOUT
// The vertex of the alpha tested depth prepass, with what the alpha test reads.
fn cutout_vertex(v: VertexIn) -> CutoutOut {
    let shading = shadings[slot_of(v.slot)];
    let material = material_fetch(shading_material(shading));
#ifdef BOX_SURFACES
    let p = placed_wind(v, place(v));
    let frame = model_frame(p);
    return cutout_out(p, material,
        vertex_shading_surface(v, shading, material, p, frame.scale, frame.normal),
        vertex_range(v.slot), slot_of(v.slot));
#else
    let p = placed_wind(v, place_mesh(v));
    let frame = model_frame(p);
    return cutout_out(p, material,
        vertex_shading(v, shading, material, p, frame.scale, frame.normal),
        vertex_range(v.slot), slot_of(v.slot));
#endif
}

#ifdef BOX_VERTEX_DATA
@vertex fn vs_depth(v: VertexIn, d: VertexData) -> CutoutOut {
    return cutout_vertex_data(v, d);
}

fn cutout_vertex_data(v: VertexIn, d: VertexData) -> CutoutOut {
    vertex_data(d);
    var o = cutout_vertex(v);
    let material = material_fetch(shading_material(shadings[slot_of(v.slot)]));
    o.reveal = reveal_edge(material, d.data0, d.data1);
    return o;
}
#else
@vertex fn vs_depth(v: VertexIn) -> CutoutOut {
    return cutout_vertex(v);
}
#endif

// The vertex of a pooled draw of the alpha tested depth prepass (pool_vertex.wgsl).
@vertex fn vs_depth_pool(p: PooledIn) -> CutoutOut {
    let index = pooled_index(p);
#ifdef BOX_VERTEX_DATA
    return cutout_vertex_data(pooled_vertex(p, index), pooled_data(p, index));
#else
    return cutout_vertex(pooled_vertex(p, index));
#endif
}

struct ClipOut {
    @builtin(position) @invariant pos: vec4f,
    @location(0) world: vec3f,
    @location(1) @interpolate(flat) cut: u32,
    @location(2) @interpolate(flat) range: u32,
};

fn clip_vertex(v: VertexIn) -> ClipOut {
#ifdef BOX_SURFACES
    let p = placed_wind(v, place(v));
#else
    let p = placed_wind(v, place_mesh(v));
#endif
    let cut = u32(transforms[slot_of(v.slot)].cell.w) >> 1u;
    return ClipOut(p.pos, p.world.xyz, cut, vertex_range(v.slot));
}

#ifdef BOX_VERTEX_DATA
@vertex fn vs_clip(v: VertexIn, d: VertexData) -> ClipOut {
    vertex_data(d);
#else
@vertex fn vs_clip(v: VertexIn) -> ClipOut {
#endif
    return clip_vertex(v);
}

@vertex fn vs_clip_pool(p: PooledIn) -> ClipOut {
    let index = pooled_index(p);
#ifdef BOX_VERTEX_DATA
    vertex_data(pooled_data(p, index));
#endif
    return clip_vertex(pooled_vertex(p, index));
}

@fragment fn fs_clip(f: ClipOut) {
    range_discard(f.range, f.pos);
    if (view_cut(f.pos) || cut_discard(f.cut, cut_world(f.world, view.origin))) {
        discard;
    }
}
#else
// The vertex of the depth prepass of a module without an alpha test: per vertex data is read
// for a WindSway with pivots and for a Skin.
#ifdef BOX_VERTEX_DATA
@vertex fn vs_depth(v: VertexIn, d: VertexData) -> DepthOut {
    vertex_data(d);
#else
@vertex fn vs_depth(v: VertexIn) -> DepthOut {
#endif
#ifdef BOX_SURFACES
    return depth_out(v.slot, placed_wind(v, place(v)));
#else
    return depth_out(v.slot, placed_wind(v, place_mesh(v)));
#endif
}

// The vertex of a pooled draw of the depth prepass (pool_vertex.wgsl).
@vertex fn vs_depth_pool(p: PooledIn) -> DepthOut {
    let index = pooled_index(p);
    let v = pooled_vertex(p, index);
#ifdef BOX_VERTEX_DATA
    vertex_data(pooled_data(p, index));
#endif
#ifdef BOX_SURFACES
    return depth_out(v.slot, placed_wind(v, place(v)));
#else
    return depth_out(v.slot, placed_wind(v, place_mesh(v)));
#endif
}
#endif
#endif
#endif

#endif
#ifndef BOX_DEPTH_ONLY
struct DrawKind {
    blend_mode: u32,
    transmissive: u32,
    alpha_cutout: u32,
    pad: u32,
};

@group(1) @binding(11) var<uniform> kind: DrawKind;

// The light scattered toward the camera (rgb) and the transmittance (a) of the aerial
// perspective of the view between a fragment and the camera, none without it or inside a sector
// that keeps it out (sector_aerial), which also keeps the height fog out.
fn aerial_medium(pos: vec4f, world: vec3f) -> vec4f {
#ifdef BOX_AERIAL
    if (view.aerial.w > 0.0 && sector_aerial()) {
        return aerial_sample(pos, world);
    }
#endif
    return vec4f(0.0, 0.0, 0.0, 1.0);
}

// Color of a fragment seen through the fog of the sectors between it and the eye (sector_fog),
// shaped for the blend equation as fogged.
fn sector_fogged(color: vec3f, alpha: f32, world: vec3f) -> vec3f {
    if (fragment_sector < 0) {
        return color;
    }

    let fog = sector_fog(world);
    switch kind.blend_mode {
        case 0u, 1u: {
            return color * fog.w + fog.rgb;
        }
        case 2u: {
            return color * fog.w + fog.rgb * alpha;
        }
        case 4u, 7u: {
            return color;
        }
        default: {
            return color * fog.w;
        }
    }
}

// Whether the height fog of the view reaches the fragment: that of the outdoors as the aerial
// perspective, the body of the Water the eye is in, which a room may hold, everywhere.
fn height_fog_reaches() -> bool {
    let mode = view.height_fog.mode;
    return sector_aerial() || (mode.y != 0u && mode.z == 0u);
}

// The aerial perspective and the height fog in front of it between a fragment and the camera,
// as aerial_medium; opaque for a fragment of the opaque image (height_fog_medium).
fn surface_medium(pos: vec4f, world: vec3f, opaque: bool) -> vec4f {
    let m = aerial_medium(pos, world);
    if (!height_fog_reaches()) {
        return m;
    }

    return height_fog_medium(m, pos, world, opaque);
}

// Color of a fragment seen through the aerial perspective, the fog volumes and the height fog
// between it and the camera, shaped for the blend equation: a fragment that covers the target
// is attenuated and adds the in scattered light weighted by its coverage, light added to or
// taken from the target is only attenuated, and a filter of the target is left as it is. A
// fragment of the opaque image takes no fog volumes, the apply draw fogs it.
fn fogged(color: vec3f, alpha: f32, pos: vec4f, world: vec3f) -> vec3f {
#ifdef BOX_BLENDED
    let mode = kind.blend_mode;
    if (mode == 4u || mode == 7u) {
        return color;
    }

    let opaque = mode == 0u;
    var m = aerial_medium(pos, world);
    if (!opaque && view.fog_grid.w > 0.0) {
        let fog = fog_froxels(pos, world);
        m = vec4f(m.rgb * fog.a + fog.rgb, m.a * fog.a);
    }

    if (height_fog_reaches()) {
        m = height_fog_medium(m, pos, world, opaque);
    }
    switch mode {
        case 0u, 1u: {
            return color * m.a + m.rgb;
        }
        case 2u: {
            return color * m.a + m.rgb * alpha;
        }
        default: {
            return color * m.a;
        }
    }
#else
    let m = surface_medium(pos, world, true);
    return color * m.a + m.rgb;
#endif
}

// Color of a surface that lets a share (passed) of the opaque snapshot behind it through, seen
// through the medium m in front of it (surface_medium): its own light is attenuated by m, and
// the snapshot already holds the light behind seen through m, so the surface passes it without
// the in scattered light of m, which covers the rest of the surface untinted.
fn seen_through(own: vec3f, passed: vec3f, snapshot: vec3f, m: vec4f) -> vec3f {
    return own * m.a + m.rgb + passed * max(snapshot - m.rgb, vec3f(0.0));
}

fn output(color: vec3f, alpha: f32) -> vec4f {
#ifdef BOX_BLENDED
    switch kind.blend_mode {
        case 0u: {
            return vec4f(color, 1.0);
        }
        case 4u, 7u: {
            return vec4f(mix(vec3f(1.0), color, alpha), alpha);
        }
        case 5u, 8u: {
            return vec4f(color * alpha, alpha);
        }
        default: {
            return vec4f(color, alpha);
        }
    }
#else
    return vec4f(color, 1.0);
#endif
}
#endif

#ifdef BOX_DEPTH_PASS
#ifndef BOX_IMPOSTORS
#ifdef BOX_CUTOUT
// Discard a fragment of the depth prepass that the DrawRange or the alpha test of its instance
// drops, as the forward pass does.
fn depth_cutout(f: CutoutOut) {
    range_discard(f.range, f.pos);
#ifdef BOX_TEXTURE_BLEND
    let albedo = blend_alpha(blend_albedo, blend_mask, blend_heights, material_sampler, blending,
        f.uv, cutout_scalars(f).w, f.object, f.object_normal);
#else
    let albedo = mapping_alpha(albedo_map, material_sampler, f.uv, cutout_scalars(f).w, f.object,
        f.object_normal);
#endif
    if (view_cut(f.pos) || cut_out_depth(f, f.alpha * albedo)) {
        discard;
    }
}

// Depth prepass of a lit view (box_gpu_draw_prepass) of an alpha tested module.
@fragment fn fs_depth(f: CutoutOut) {
    depth_cutout(f);
}

// Overdraw heat map of a view (box_gpu_debug_overdraw_record): the prepass again, adding one to
// the count of its kind where its fragment passes, the alpha tested modules in green.
@fragment fn fs_count(f: CutoutOut) -> @location(0) vec4f {
    depth_cutout(f);
    return vec4f(0.0, 1.0, 0.0, 0.0);
}

// Outline mask of a view (gpu_outline.c): the prepass again, adding the blend constant of the
// draw where its fragment passes.
@fragment fn fs_mask(f: CutoutOut) -> @location(0) vec4f {
    depth_cutout(f);
    return vec4f(1.0);
}
#else
// Depth prepass of a lit view (box_gpu_draw_prepass) of a module without an alpha test, which
// discards what the dither of a DrawRange drops.
@fragment fn fs_depth(f: DepthOut) {
    range_discard(f.range, f.pos);
    if (view_cut(f.pos)) {
        discard;
    }
}

// Overdraw heat map of a view (box_gpu_debug_overdraw_record): the prepass again, adding one to
// the count of its kind where its fragment passes, the plain modules in red.
@fragment fn fs_count(f: DepthOut) -> @location(0) vec4f {
    range_discard(f.range, f.pos);
    return vec4f(1.0, 0.0, 0.0, 0.0);
}

// Outline mask of a view (gpu_outline.c): the prepass again, adding the blend constant of the
// draw where its fragment passes.
@fragment fn fs_mask(f: DepthOut) -> @location(0) vec4f {
    range_discard(f.range, f.pos);
    return vec4f(1.0);
}
#endif
#endif

#endif
