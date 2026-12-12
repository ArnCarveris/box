// Forward pass and depth prepass of the tiles of a Terrain (box.terrain), which always draw with
// this shader with the terrain shader features of their scene
// (Scene.terrain): texture_blend, triplanar and texture_layers. A tile reads the values of
// its surface from the surface stream (TerrainTileParams), its heights from the surface assets
// of the grid mesh, and passes on only what its fragments read (TerrainOut). The fragments are
// lit as the mesh shader lights them: a GGX specular and a Lambert diffuse lobe.
//
// fs_terrain shades the layers of the TextureBlend of the terrain weighed by the masks of the
// tile (BLEND_TERRAIN), and beyond the blades of a Grass on the terrain its far field
// (terrain_grass), fs_terrain_plain the PbrTextures of a terrain without one. With
// BOX_TEXTURE_LAYERS both apply the TextureLayers of the
// terrain. vs_terrain_bake and fs_terrain_bake bake the material of a tile with masks into its
// cell of the bake atlas of the grid mesh (box_gpu_terrain_bake).
#include "include/mesh_common.wgsl"
#include "include/mesh_indirect.wgsl"
#include "include/mesh_direct.wgsl"
#include "include/mesh_surface.wgsl"
#include "include/mesh_blend.wgsl"
#include "include/mesh_shade.wgsl"
#include "include/terrain_bake.wgsl"
#include "include/grass_field.wgsl"
#include "include/grass_wind.wgsl"
#include "include/hex_tiling.wgsl"
#ifdef BOX_TEXTURE_LAYERS
#include "include/mesh_layers.wgsl"
#endif

// The bake atlas of the grid mesh of a terrain blend (gpu_terrain.c), blending.bake describing
// it: layer 0 the square root of the albedo and the occlusion (0 for a cell not baked), layer 1
// x and z of the normal as n * 0.5 + 0.5, the roughness and the metallic, layer 2 the light of
// the sun the heights let through and their ambient occlusion. The cell of slot s is s %
// columns across and s / columns down, the bake of the tile at its left and the bake of the next
// coarser level, half the intervals, right of it.
@group(1) @binding(18) var terrain_bake: texture_2d_array<f32>;

override TERRAIN_PALETTE: bool = false;

// What a vertex of a tile passes on. uv.xy the UVs of the material, the TextureTransform of the
// mesh UVs or the offset of a projected mapping (mapping_offset), uv.zw the grid uv of the
// morphed vertex, where the fragments read the masks and the bake. object what a projected
// mapping projects (mapping_world). color the color of the material and its alpha; tile the
// slot of the tile, the focus relative to its center and the morph distances in tile sizes
// (pack2x16float); material its metallic and roughness, 1 plus its mapping blend (0 without a
// mapping) and its emission (pack2x16float); extra the planet light slot in its second byte and
// the dither code of the DrawRange in its high half. ground the place of the vertex on the grid
// of the TileTerrain of the terrain in tiles from its center, as the surface of the tile places
// the tile on it.
struct TerrainOut {
    @builtin(position) @invariant pos: vec4f,
    @location(0) world: vec3f,
    @location(1) normal: vec3f,
    @location(2) uv: vec4f,
    @location(3) object: vec4f,
    @location(4) @interpolate(flat) color: vec4f,
    @location(5) @interpolate(flat) tile: vec4u,
    @location(6) @interpolate(flat) material: vec4u,
    @location(7) @interpolate(flat) extra: u32,
    @location(8) ground: vec2f,
    @location(9) height: f32,
};

// The TerrainTileParams of the instance of a slot, from its surface.
fn terrain_tile(slot: u32) -> TerrainTileParams {
    return TerrainTileParams(surfaces[slot].p[1], surfaces[slot].p[2], surfaces[slot].p[3],
        surfaces[slot].p[4], surfaces[slot].p[5]);
}

// Clip position of a vertex of a tile, as vs_terrain and vs_terrain_depth place it.
fn terrain_clip(slot: u32, local: vec3f) -> vec4f {
    let world = instance_model(transforms[slot], view.origin) * vec4f(local, 1.0);
    return view.view_proj * world;
}

fn terrain_vertex_out(v: VertexIn) -> TerrainOut {
    let slot = slot_of(v.slot);
    surface_asset_base = v.draw.x;
    let t = terrain_tile(slot);
    let placed = terrain_vertex_of(t, v.position);
    let model = instance_model(transforms[slot], view.origin);
    let world = model * vec4f(placed.position, 1.0);
    let p = Placed(model, placed.normal, world, view.view_proj * world, placed.position,
        vec3f(0.0), vec4f(0.0, 0.0, 0.0, 1.0));
    let frame = model_frame(p);
    let shading = shadings[slot];
    let material = material_fetch(shading_material(shading));
    let tint = select(mesh_shading_tint(shading), vec4f(0.0, 0.0, 0.0, 1.0),
        view.reflection.y != 0u);
    let size = max(t.shape.x, 1e-6);
    var o: TerrainOut;
    o.pos = terrain_clip(slot, placed.position);
    o.world = world.xyz;
    o.normal = frame.normal;
    o.color = vec4f(material_color(material, tint), shading.alpha);
    o.object = vec4f(0.0, 0.0, 0.0, 1.0);
    o.uv = vec4f(v.uv * material.uv.xy + material.uv.zw, terrain_grid / (t.grid.w - 1.0));
    let ground = surfaces[slot].p[6];
    o.ground = ground.xy + (o.uv.zw - vec2f(0.5)) * ground.z;
    let origin = render_origin(view.origin);
    o.height = world.y + f32(origin.whole.y) + origin.rest.y;
    var mapped = 0.0;
    if (material_mapped(material)) {
        mapped = 1.0 + material_blend(material);
        o.uv = vec4f(mapping_offset(material), o.uv.zw);
        if (material_world(material) || material_frame(material)) {
            o.object = mapping_world(material, world.xyz, render_origin(view.origin));
        } else {
            o.object = mapping_object(material, v.position, frame.scale);
        }
    }
    o.tile = vec4u(u32(t.grid.x), pack2x16float(t.morph.xy / size),
        pack2x16float(t.morph.zw / size), 0u);
    o.material = vec4u(pack2x16float(vec2f(material.metallic, material.roughness)),
        pack2x16float(vec2f(mapped, material.uv.y / max(material.mapping_size, 1e-6))),
        pack2x16float(material.emissive.xy),
        pack2x16float(vec2f(material.emissive.z, 0.0)));
    o.extra = vertex_range(v.slot) << 16u;
#ifdef BOX_PLANET_LIGHT
    o.extra |= shading_planet(shading) << 8u;
#endif
    return o;
}

@vertex fn vs_terrain(v: VertexIn) -> TerrainOut {
    return terrain_vertex_out(v);
}

@vertex fn vs_terrain_depth(v: VertexIn) -> DepthOut {
    let slot = slot_of(v.slot);
    surface_asset_base = v.draw.x;
    return DepthOut(terrain_clip(slot, terrain_position_of(terrain_tile(slot), v.position)),
        vertex_range(v.slot));
}

fn tf_metallic_roughness(f: TerrainOut) -> vec2f {
    return unpack2x16float(f.material.x);
}

fn tf_mapped(f: TerrainOut) -> f32 {
    return unpack2x16float(f.material.y).x;
}

fn tf_emissive(f: TerrainOut) -> vec3f {
    return vec3f(unpack2x16float(f.material.z), unpack2x16float(f.material.w).x);
}

// Morph factor of a fragment at a grid uv, as the vertex stage morphs the grid.
fn terrain_fragment_morph(f: TerrainOut, uv: vec2f) -> f32 {
    let focus = unpack2x16float(f.tile.y);
    let morph = unpack2x16float(f.tile.z);
    let d = length(uv - vec2f(0.5) - focus);
    return clamp((d - morph.x) / max(morph.y - morph.x, 1e-4), 0.0, 1.0);
}

// The masks of a fragment of a terrain tile with masks: those of its tile at its grid uv, faded
// into the masks of the next coarser level, at every second texel of the window, by the morph
// factor of its distance to the focus, as the vertex stage morphs the grid (terrain_vertex_of),
// so at the edge of its range the tile has the masks of the coarser tiles it meets. The cell of
// slot s in the mask atlas is s % columns across and s / columns down, twice as wide as the
// masks: the masks of the tile at its left, the coarse ones at the right. The border texels of
// the cells keep the bilinear filter of the sampler within a cell; the coarse masks are only read
// where the tile morphs.
fn terrain_mask(f: TerrainOut) -> vec4f {
    if (TERRAIN_PALETTE || (blending.flags & BLEND_MASKED) == 0u ||
        (blending.flags & BLEND_TILES) != 0u) {
        return vec4f(1.0, 0.0, 0.0, 0.0);
    }
    let texels = f32(blending.terrain & 0xFFFFu);
    let columns = max(blending.terrain >> 16u, 1u);
    let slot = f.tile.x;
    let origin = vec2f(f32(slot % columns) * 2.0 * texels, f32(slot / columns) * texels);
    let dims = vec2f(textureDimensions(blend_mask));
    let steps = texels - 1.0 - 2.0 * TERRAIN_BORDER;
    let uv = f.uv.zw;
    let t = uv * steps + vec2f(TERRAIN_BORDER);
    var mask = textureSampleLevel(blend_mask, material_sampler, (origin + t + vec2f(0.5)) / dims,
        0.0);
    let k = terrain_fragment_morph(f, uv);
    if (k > 0.0) {
        let coarse = textureSampleLevel(blend_mask, material_sampler,
            (origin + vec2f(texels, 0.0) + t * 0.5 + vec2f(0.5)) / dims, 0.0);
        mask = mix(mask, coarse, k);
    }
    return mask;
}

// Bake texels per pixel below which a terrain fragment shades its material in full, and above
// which it takes its bake alone; it fades between them.
const TERRAIN_BAKE_NEAR: f32 = 0.7;
const TERRAIN_BAKE_FAR: f32 = 1.4;

// Up component of the normal below which a terrain fragment takes none of the light of its bake,
// which the bake spreads top down over a steep face, and above which it takes all of it.
const TERRAIN_BAKE_STEEP: f32 = 0.35;
const TERRAIN_BAKE_FLAT: f32 = 0.6;

// The material of a terrain fragment from its bake (terrain_bake_material).
struct TerrainBaked {
    albedo: vec3f,
    occlusion: f32,
    normal: vec3f,
    roughness: f32,
    metallic: f32,
};

// Where a fragment of a terrain tile reads its bake: the uv of its texel in the cell of its tile,
// in the cell of the next coarser level, and the fade between them as terrain_mask fades the
// masks.
struct TerrainBakeAt {
    fine: vec2f,
    coarse: vec2f,
    morph: f32,
};

fn terrain_bake_at(f: TerrainOut) -> TerrainBakeAt {
    let uv = clamp(f.uv.zw, vec2f(0.0), vec2f(1.0));
    let texels = f32(blending.bake & 0xFFFFu);
    let columns = max(blending.bake >> 16u, 1u);
    let coarse = floor((texels + 1.0) * 0.5);
    let slot = f.tile.x;
    let origin = vec2f(f32(slot % columns) * (texels + coarse), f32(slot / columns) * texels);
    let dims = vec2f(textureDimensions(terrain_bake));
    return TerrainBakeAt((origin + vec2f(0.5) + uv * (texels - 1.0)) / dims,
        (origin + vec2f(texels + 0.5, 0.5) + uv * (coarse - 1.0)) / dims,
        terrain_fragment_morph(f, uv));
}

// A layer of the bake of a terrain fragment.
fn terrain_bake_layer(at: TerrainBakeAt, layer: u32) -> vec4f {
    var v = textureSampleLevel(terrain_bake, material_sampler, at.fine, layer, 0.0);
    if (at.morph > 0.0) {
        let c = textureSampleLevel(terrain_bake, material_sampler, at.coarse, layer, 0.0);
        v = select(mix(v, c, at.morph), vec4f(0.0), layer == 2u && c.a == 0.0);
    }
    return v;
}

// Whether the fragments of the batch have a bake atlas.
fn terrain_baking() -> bool {
    return (blending.flags & (BLEND_TERRAIN | BLEND_MASKED)) == (BLEND_TERRAIN | BLEND_MASKED) &&
        blending.bake != 0u;
}

// How far the bake of a fragment of a terrain tile stands in for its material, by the texels of
// the bake a pixel covers: from the coarse derivatives of its grid uv, so a quad takes one side,
// and their determinant, so a steep face whose pixels cover few texels shades in full. 0 without
// a bake atlas.
@diagnostic(off, derivative_uniformity)
fn terrain_bake_far(f: TerrainOut) -> f32 {
    let texels = f32(blending.bake & 0xFFFFu);
    let jx = dpdxCoarse(f.uv.zw);
    let jy = dpdyCoarse(f.uv.zw);
    let reach = sqrt(abs(jx.x * jy.y - jx.y * jy.x)) * max(texels - 1.0, 1.0);
    return select(0.0, smoothstep(TERRAIN_BAKE_NEAR, TERRAIN_BAKE_FAR, reach), terrain_baking());
}

// The light of the bake of a fragment of a terrain tile: x the light of the sun its heights let
// through, y their ambient occlusion and w 1 where the bake exists; (1, 1, 0, 0) without one.
fn terrain_bake_light(f: TerrainOut) -> vec4f {
    if (!terrain_baking()) {
        return vec4f(1.0, 1.0, 0.0, 0.0);
    }
    let c = terrain_bake_layer(terrain_bake_at(f), 2u);
    return select(vec4f(c.r, c.g, c.b, 1.0), vec4f(1.0, 1.0, 0.0, 0.0), c.a == 0.0);
}

// The material of the bake of a fragment of a terrain tile with one (terrain_bake_light).
fn terrain_bake_material(f: TerrainOut) -> TerrainBaked {
    let at = terrain_bake_at(f);
    let a = terrain_bake_layer(at, 0u);
    let b = terrain_bake_layer(at, 1u);
    let nxz = b.rg * 2.0 - 1.0;
    return TerrainBaked(a.rgb * a.rgb, a.a,
        normalize(vec3f(nxz.x, sqrt(max(1.0 - dot(nxz, nxz), 0.0)), nxz.y)), b.b, b.a);
}

// The two layers of the TextureBlend a fragment shades, the two that weigh the most, and their
// weights, normalized; b has a weight of 0 where one layer is alone.
struct TerrainPair {
    a: u32,
    b: u32,
    w: vec2f,
};

fn terrain_pair(w: vec4f) -> TerrainPair {
    var a = 0u;
    for (var k = 1u; k < 4u; k++) {
        if (w[k] > w[a]) {
            a = k;
        }
    }
    var b = select(0u, 1u, a == 0u);
    for (var k = 0u; k < 4u; k++) {
        if (k != a && w[k] > w[b]) {
            b = k;
        }
    }
    let sum = max(w[a] + w[b], 1e-6);
    return TerrainPair(a, b, vec2f(w[a], w[b]) / sum);
}

// The weights of a pair of layers shaped by their heights at uv, as blend_height_weights shapes
// the weights of all four: each weight w times exp(contrast * (h + w - m)), m the largest h + w,
// normalized, and a layer under BLEND_HEIGHT_DROP of the sum dropped.
fn terrain_pair_heights(p: TerrainPair, uv: vec2f, gx: vec2f, gy: vec2f) -> vec2f {
    if (!(blending.contrast > 0.0) || p.w.y <= 0.0) {
        return p.w;
    }
    var h = vec2f(0.5);
    let ta = blending.transforms[p.a];
    let tb = blending.transforms[p.b];
    if ((blending.flags & (BLEND_HEIGHT << p.a)) != 0u) {
        h.x = textureSampleGrad(blend_heights, material_sampler, uv * ta.xy + ta.zw, p.a,
            gx * ta.xy, gy * ta.xy).r;
    }
    if ((blending.flags & (BLEND_HEIGHT << p.b)) != 0u) {
        h.y = textureSampleGrad(blend_heights, material_sampler, uv * tb.xy + tb.zw, p.b,
            gx * tb.xy, gy * tb.xy).r;
    }
    let s = h + p.w;
    let m = max(s.x, s.y);
    var o = p.w * exp(blending.contrast * (s - vec2f(m)));
    let sum = o.x + o.y;
    if (!(sum > 1e-12)) {
        return p.w;
    }
    o = select(vec2f(0.0), o, o > vec2f(sum * BLEND_HEIGHT_DROP));
    return o / (o.x + o.y);
}

// How low a fragment lies in the heights of a pair of layers for the cavity of the
// TextureLayers: 1 - their height, weighted as they blend; 0 without heights.
fn terrain_pair_low(p: TerrainPair, w: vec2f, uv: vec2f, gx: vec2f, gy: vec2f) -> f32 {
    if (!(blending.contrast > 0.0)) {
        return 0.0;
    }
    var h = 0.0;
    var sum = 0.0;
    for (var i = 0u; i < 2u; i++) {
        let k = select(p.a, p.b, i == 1u);
        if (w[i] > 0.0 && (blending.flags & (BLEND_HEIGHT << k)) != 0u) {
            let t = blending.transforms[k];
            h += w[i] * textureSampleGrad(blend_heights, material_sampler, uv * t.xy + t.zw, k,
                gx * t.xy, gy * t.xy).r;
            sum += w[i];
        }
    }
    return select(0.0, clamp(1.0 - h / sum, 0.0, 1.0), sum > 0.0);
}

// The weighted albedo, ORM and tangent space normal of a pair of layers at uv.
struct BlendSample {
    albedo: vec4f,
    orm: vec3f,
    normal: vec3f,
};

fn terrain_pair_sample(p: TerrainPair, w: vec2f, uv: vec2f, gx: vec2f, gy: vec2f,
    tint: vec3f) -> BlendSample {
    var o: BlendSample;
    o.albedo = vec4f(0.0);
    o.orm = vec3f(0.0);
    var m = vec3f(0.0);
    for (var i = 0u; i < 2u; i++) {
        if (w[i] <= 0.0) {
            continue;
        }
        let k = select(p.a, p.b, i == 1u);
        let t = blending.transforms[k];
        let at = uv * t.xy + t.zw;
        let lx = gx * t.xy;
        let ly = gy * t.xy;
        let shade = select(vec3f(1.0), tint, k + 1u == (blending.strata & 0xffu));
        o.albedo += w[i] * textureSampleGrad(blend_albedo, material_sampler, at, k, lx, ly) *
            vec4f(shade, 1.0);
        o.orm += w[i] * textureSampleGrad(blend_orm, material_sampler, at, k, lx, ly).rgb;
        m += w[i] * (textureSampleGrad(blend_normal, material_sampler, at, k, lx, ly).xyz * 2.0 -
            1.0);
    }
    o.normal = select(vec3f(0.0, 0.0, 1.0), normalize(m), dot(m, m) > 1e-12);
    return o;
}

// The weights of the projections of a triplanar mapping a fragment samples: the dominant axis
// and the next one (biplanar), renormalized.
fn terrain_biplanar(w: vec3f, dominant: u32) -> vec3f {
    var second = select(0u, 1u, dominant == 0u);
    for (var k = 0u; k < 3u; k++) {
        if (k != dominant && w[k] > w[second]) {
            second = k;
        }
    }
    var o = vec3f(0.0);
    o[dominant] = w[dominant];
    o[second] = w[second];
    return o / max(o.x + o.y + o.z, 1e-6);
}

// Meters the height of layer 0 repeats over for the two scales of the variation of the albedo
// of a terrain (TextureBlend.variation), the share of the smaller scale, what the difference of
// a height from the mean height is scaled by, and how the brightness of red, green and blue
// follows it: a brighter patch is warmer.
const TERRAIN_VARIATION_PERIODS: vec2f = vec2f(307.0, 67.0);
const TERRAIN_VARIATION_FINE: f32 = 0.6;
const TERRAIN_VARIATION_GAIN: f32 = 3.0;
const TERRAIN_VARIATION_TINT: vec3f = vec3f(1.0, 0.85, 0.6);

// What the albedo of the layers of a terrain fragment is multiplied by for the variation of the
// blend: the height of layer 0 stretched over TERRAIN_VARIATION_PERIODS of the absolute world,
// so it stays in place across moves of the render origin, less its mean, the last level of its
// mips. 1 without a variation or a height.
@diagnostic(off, derivative_uniformity)
fn terrain_variation(f: TerrainOut) -> vec3f {
    let gx = dpdx(f.world.xz);
    let gy = dpdy(f.world.xz);
    if (!(blending.variation > 0.0) || (blending.flags & BLEND_HEIGHT) == 0u ||
        !(blending.contrast > 0.0)) {
        return vec3f(1.0);
    }

    let o = render_origin(view.origin);
    let wide = TERRAIN_VARIATION_PERIODS.x;
    let fine = TERRAIN_VARIATION_PERIODS.y;
    let at_wide = (f.world.xz + vec2f(o.whole.xz % i32(wide)) + o.rest.xz) / wide;
    let at_fine = (f.world.xz + vec2f(o.whole.xz % i32(fine)) + o.rest.xz) / fine;
    let a = textureSampleGrad(blend_heights, material_sampler, at_wide, 0u, gx / wide,
        gy / wide).r;
    let b = textureSampleGrad(blend_heights, material_sampler, at_fine.yx, 0u, gx.yx / fine,
        gy.yx / fine).r;
    let mean = textureSampleLevel(blend_heights, material_sampler, vec2f(0.5), 0u,
        f32(textureNumLevels(blend_heights))).r;
    let k = clamp(TERRAIN_VARIATION_GAIN * ((a - mean) + TERRAIN_VARIATION_FINE * (b - mean)),
        -1.0, 1.0);
    return max(vec3f(1.0) + blending.variation * k * TERRAIN_VARIATION_TINT, vec3f(0.0));
}

const STRATA_SPAN: i32 = 30720;

struct TerrainStrata {
    lift: f32,
    tint: vec3f,
};

fn strata_hash(c: vec2i, seed: u32) -> f32 {
    let h = (bitcast<u32>(c.x) * 0x8da6b343u) ^ (bitcast<u32>(c.y) * 0xd8163841u) ^
        (seed * 0xcb1ab31fu);
    return f32(hash_lowbias32(h) >> 8u) / 16777216.0;
}

fn strata_noise(p: vec2f, period: i32, seed: u32) -> f32 {
    let i = vec2i(floor(p));
    let f = fract(p);
    let u = f * f * (3.0 - 2.0 * f);
    let a = ((i % period) + period) % period;
    let b = (((i + 1) % period) + period) % period;
    let h00 = strata_hash(a, seed);
    let h10 = strata_hash(vec2i(b.x, a.y), seed);
    let h01 = strata_hash(vec2i(a.x, b.y), seed);
    let h11 = strata_hash(b, seed);
    return mix(mix(h00, h10, u.x), mix(h01, h11, u.x), u.y);
}

fn terrain_strata(f: TerrainOut) -> TerrainStrata {
    var s: TerrainStrata;
    s.lift = 0.0;
    s.tint = vec3f(1.0);
    let fold = blending.strata_fold;
    let tint = f32((blending.strata >> 8u) & 0xffu) / 255.0;
    if ((blending.strata & 0xffu) == 0u || (fold <= 0.0 && tint <= 0.0)) {
        return s;
    }

    let o = render_origin(view.origin);
    let p = f.world + o.rest + vec3f(o.whole % vec3i(STRATA_SPAN));
    let broad = strata_noise(p.xz / 320.0, STRATA_SPAN / 320, 11u) * 2.0 - 1.0;
    let fine = strata_noise(p.xz / 96.0, STRATA_SPAN / 96, 12u) * 2.0 - 1.0;
    let beds = strata_noise(vec2f(p.y / 40.0, 0.5), STRATA_SPAN / 40, 13u) * 2.0 - 1.0;
    let lift = fold * (broad + 0.4 * fine + 0.6 * beds);
    let period = STRATA_SPAN / 30;
    let y = (p.y + lift) / 30.0;
    let t = y + 0.45 * (strata_noise(vec2f(y * 0.5, 3.5), period / 2, 16u) * 2.0 - 1.0);
    let c = i32(floor(t));
    let a = ((c % period) + period) % period;
    let b = (((c + 1) % period) + period) % period;
    let edge = smoothstep(0.8, 1.0, fract(t));
    let band = mix(strata_hash(vec2i(a, 0), 14u), strata_hash(vec2i(b, 0), 14u), edge) * 2.0 -
        1.0;
    let hue = mix(strata_hash(vec2i(a, 0), 15u), strata_hash(vec2i(b, 0), 15u), edge) * 2.0 - 1.0;
    s.lift = lift * unpack2x16float(f.material.y).y;
    s.tint = max(vec3f(1.0) + tint * (band * vec3f(1.0, 0.94, 0.86) +
        hue * vec3f(0.35, 0.05, -0.3)), vec3f(0.0));
    return s;
}

// The layers of a fragment of a TextureBlend and how low it lies in their heights.
struct TerrainLayers {
    layers: Layers,
    low: f32,
};

// The tiling and rotation of the kind of a slice of a TileTerrain (TextureVariation), then 1
// where it has an ORM image and 1 where it has a normal image.
fn terrain_kind(s: u32) -> vec4f {
    return unpack4x8unorm(blending.tiling[s / 4u][s % 4u]);
}

// The ORM of the kind of slice s at at, white without an ORM image.
fn terrain_kind_orm(kind: vec4f, s: u32, at: vec2f, lx: vec2f, ly: vec2f) -> vec3f {
    if (kind.z < 0.5) {
        return vec3f(1.0);
    }
    return textureSampleGrad(blend_orm, material_sampler, at, s, lx, ly).rgb;
}

// The tangent space normal of the kind of slice s at at, flat without a normal image.
fn terrain_kind_normal(kind: vec4f, s: u32, at: vec2f, lx: vec2f, ly: vec2f) -> vec3f {
    if (kind.w < 0.5) {
        return vec3f(0.0, 0.0, 1.0);
    }
    return textureSampleGrad(blend_normal, material_sampler, at, s, lx, ly).xyz * 2.0 - 1.0;
}

// Where variant v of an atlas of cols columns holds the place f of its cell.
fn terrain_tile_cell(v: u32, f: vec2f, cols: f32) -> vec2f {
    let cell = vec2f(f32((v % 4u) + 4u * (v / 16u)), f32((v / 4u) % 4u));
    return (cell + f) / vec2f(cols, 4.0);
}

// The whole tile of the kind of slice s hex tiled at the corners t (hex_tiling.wgsl), with the
// derivatives gx and gy of the place in repeats, kept from the edges of a cell by edge. A corner
// of an atlas with whole variants 16..31 takes one of the whole variants at random. The normal
// turns with its corner.
fn terrain_tile_hex(kind: vec4f, s: u32, t: HexTiles, gx: vec2f, gy: vec2f, edge: f32,
    cols: f32) -> BlendSample {
    let unit = vec2f(cols, 4.0);
    var albedo: array<vec4f, 3>;
    var orm: array<vec3f, 3>;
    var normal: array<vec3f, 3>;
    var l = vec3f(0.0);
    for (var k = 0u; k < 3u; k++) {
        if (t.w[k] <= 0.0) {
            continue;
        }
        let id = t.id[k];
        let v = select(15u, 16u + ((id >> 1u) & 15u), cols > 4.0 && (id & 1u) != 0u);
        let at = terrain_tile_cell(v, clamp(fract(t.at[k]), vec2f(edge), vec2f(1.0 - edge)),
            cols);
        let lx = hex_turn(gx, t.turn[k]) / unit;
        let ly = hex_turn(gy, t.turn[k]) / unit;
        albedo[k] = textureSampleGrad(blend_albedo, material_sampler, at, s, lx, ly);
        orm[k] = terrain_kind_orm(kind, s, at, lx, ly);
        normal[k] = hex_normal(terrain_kind_normal(kind, s, at, lx, ly), t.turn[k]);
        l[k] = dot(albedo[k].rgb, HEX_LUMA);
    }
    let w = hex_weights(t, l);
    var o: BlendSample;
    o.albedo = w.x * albedo[0] + w.y * albedo[1] + w.z * albedo[2];
    o.orm = w.x * orm[0] + w.y * orm[1] + w.z * orm[2];
    o.normal = w.x * normal[0] + w.y * normal[1] + w.z * normal[2];
    return o;
}

// The whole tile of the kinds of a fragment of a TileTerrain at p in repeats, the variant 15 of
// their atlases or hex tiled by the TextureVariation of a kind, weighed as the cell of the
// fragment weighs them, with the screen derivatives of p, kept from the edges of the cell as
// blend_tiles keeps them.
fn terrain_tile_whole(b: BlendFragment, p: vec2f, gx: vec2f, gy: vec2f, cols: f32)
    -> BlendSample {
    let cell = f32(textureDimensions(blend_albedo).y) * 0.25;
    let reach = max(max(length(gx), length(gy)) * cell, 1e-6);
    let lod = clamp(log2(reach), 0.0, max(log2(cell) - 1.0, 0.0));
    let squeeze = min(exp2(lod) / reach, 1.0);
    let edge = min(0.5 * reach * squeeze / cell, 0.25);
    let at = (vec2f(3.0) + clamp(fract(p), vec2f(edge), vec2f(1.0 - edge))) / vec2f(cols, 4.0);
    let lx = gx * squeeze / vec2f(cols, 4.0);
    let ly = gy * squeeze / vec2f(cols, 4.0);
    var o: BlendSample;
    o.albedo = vec4f(0.0);
    o.orm = vec3f(0.0);
    var m = vec3f(0.0);
    for (var k = 0u; k < 4u; k++) {
        if (b.w[k] <= 0.0) {
            continue;
        }
        let s = b.slice[k];
        let kind = terrain_kind(s);
        if (kind.x > 0.0) {
            let h = terrain_tile_hex(kind, s, hex_tiles(p, kind.x, kind.y), gx * squeeze,
                gy * squeeze, edge, cols);
            o.albedo += b.w[k] * h.albedo;
            o.orm += b.w[k] * h.orm;
            m += b.w[k] * h.normal;
            continue;
        }
        o.albedo += b.w[k] * textureSampleGrad(blend_albedo, material_sampler, at, s, lx, ly);
        o.orm += b.w[k] * terrain_kind_orm(kind, s, at, lx, ly);
        m += b.w[k] * terrain_kind_normal(kind, s, at, lx, ly);
    }
    o.normal = select(vec3f(0.0, 0.0, 1.0), normalize(m), dot(m, m) > 1e-12);
    return o;
}

// Value noise of the macro variation at p, -1..1, smooth across the lattice of a seed.
fn terrain_macro_noise(p: vec2f, seed: u32) -> f32 {
    let i = vec2i(floor(p));
    let f = p - floor(p);
    let u = f * f * (3.0 - 2.0 * f);
    let k = seed * 0x9e3779b9u;
    let a = f32(hash_lowbias32(tile_hash(i) ^ k) >> 8u);
    let b = f32(hash_lowbias32(tile_hash(i + vec2i(1, 0)) ^ k) >> 8u);
    let c = f32(hash_lowbias32(tile_hash(i + vec2i(0, 1)) ^ k) >> 8u);
    let d = f32(hash_lowbias32(tile_hash(i + vec2i(1, 1)) ^ k) >> 8u);
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y) / 8388608.0 - 1.0;
}

// How the brightness of red, green and blue follows the brightness of the macro variation, and
// its hue, and how far the roughness follows the brightness.
const TERRAIN_MACRO_BRIGHT: vec3f = vec3f(0.85, 0.8, 0.7);
const TERRAIN_MACRO_HUE: vec3f = vec3f(0.3, 0.08, -0.35);
const TERRAIN_MACRO_ROUGH: f32 = 0.3;

// How the macro variation of a TileTerrain on a Terrain changes the brightness, hue and
// roughness of its kinds at the place g on its grid in tiles: the factor of the albedo and of
// the roughness. Brighter patches are drier, warmer and rougher.
fn terrain_macro(g: vec2f) -> vec4f {
    return terrain_macro_at(g, blending.macro_variation.x, blending.macro_variation.y);
}

fn terrain_macro_at(g: vec2f, amount: f32, patches: f32) -> vec4f {
    if (!(amount > 0.0)) {
        return vec4f(1.0);
    }
    let q = g * patches;
    let bright = 0.7 * terrain_macro_noise(q, 1u) + 0.3 * terrain_macro_noise(q * 2.7 + 13.1, 2u);
    let hue = terrain_macro_noise(q * 0.8 + 41.7, 3u);
    let tint = vec3f(1.0) + amount * (TERRAIN_MACRO_BRIGHT * bright +
        TERRAIN_MACRO_HUE * hue);
    return vec4f(max(tint, vec3f(0.0)), max(1.0 + amount * TERRAIN_MACRO_ROUGH * bright, 0.0));
}

// The kinds of a fragment of a terrain with a TileTerrain (BLEND_TILES), from above as the
// TileTerrain draws them on the cell of the dual grid of its kind grid the fragment is in, which
// weighs the at most four kinds of the cell, with u along +x and v along +z. The lowest kind of
// the cell, whole, is hex tiled by its TextureVariation; a kind over it keeps the shape and the
// detail of its variant and takes the difference of the hex tiled whole tile from the whole tile
// at the place, so it meets the whole cells of the kind without a seam. With a triplanar mapping
// the steep faces take the whole tiles of the same kinds by the same weights on the x and z
// projections of the mapping, a tile per repeat. The macro variation of the TileTerrain applies
// to both.
@diagnostic(off, derivative_uniformity)
fn terrain_tile_layers(f: TerrainOut, geometric: vec3f) -> TerrainLayers {
    let size = vec2f(textureDimensions(blend_mask));
    var b: BlendFragment;
    b.uv = (f.ground + size * 0.5) / size;
    b.gx = dpdx(b.uv);
    b.gy = dpdy(b.uv);
    b.px = dpdx(f.world);
    b.py = dpdy(f.world);
    b.tiled = BLEND_TILES;
    let n = blend_tiles_cell(&b);
    let cols = tile_cols();
    let unit = vec2f(cols, 4.0);
    let p = b.uv * size - 0.5;
    var top: BlendSample;
    top.albedo = vec4f(0.0, 0.0, 0.0, 1.0);
    top.orm = vec3f(0.0);
    var m = vec3f(0.0);
    var w = vec4f(0.0);
    for (var j = 0u; j < n; j++) {
        let s = b.slice[j];
        let at = tile_at(b, b.cell[j], cols);
        let kind = terrain_kind(s);
        var a = vec4f(1.0);
        if (j > 0u || !(kind.x > 0.0)) {
            a = textureSampleGrad(blend_albedo, material_sampler, at, s, b.tx, b.ty);
        }
        let alpha = select(a.a, 1.0, j == 0u);
        w = w * (1.0 - alpha);
        w[j] = alpha;
        if (alpha <= 0.0) {
            continue;
        }
        var orm = vec3f(1.0);
        var normal = vec3f(0.0, 0.0, 1.0);
        if (kind.x > 0.0 && j == 0u) {
            let h = terrain_tile_hex(kind, s, hex_tiles(p, kind.x, kind.y), b.tx * unit,
                b.ty * unit, b.edge, cols);
            a = vec4f(h.albedo.rgb, 1.0);
            orm = h.orm;
            normal = h.normal;
        } else {
            orm = terrain_kind_orm(kind, s, at, b.tx, b.ty);
            normal = terrain_kind_normal(kind, s, at, b.tx, b.ty);
        }
        if (kind.x > 0.0 && j > 0u) {
            let h = terrain_tile_hex(kind, s, hex_tiles(p, kind.x, kind.y), b.tx * unit,
                b.ty * unit, b.edge, cols);
            let whole = terrain_tile_cell(15u, b.f, cols);
            a = vec4f(clamp(a.rgb + h.albedo.rgb - textureSampleGrad(blend_albedo,
                material_sampler, whole, s, b.tx, b.ty).rgb, vec3f(0.0), vec3f(1.0)), a.a);
            orm = clamp(orm + h.orm - terrain_kind_orm(kind, s, whole, b.tx, b.ty), vec3f(0.0),
                vec3f(1.0));
            normal += h.normal - terrain_kind_normal(kind, s, whole, b.tx, b.ty);
        }
        top.albedo = vec4f(mix(top.albedo.rgb, a.rgb, alpha), 1.0);
        top.orm = mix(top.orm, orm, alpha);
        m = mix(m, normal, alpha);
    }
    b.w = w;
    top.normal = select(vec3f(0.0, 0.0, 1.0), normalize(m), dot(m, m) > 1e-12);
    let tangent = tangent_along(vec3f(1.0, 0.0, 0.0), geometric);
    let bitangent = tangent_along(vec3f(0.0, 0.0, -1.0), geometric);
    var o: TerrainLayers;
    o.low = 0.0;
    o.layers.emissive = vec3f(1.0);
    o.layers.frame = Frame(tangent, bitangent, false);
    o.layers.albedo = top.albedo;
    o.layers.orm = top.orm;
    var normal = tangent * top.normal.x + bitangent * top.normal.y + geometric * top.normal.z;
#ifdef BOX_TRIPLANAR
    let mapped = tf_mapped(f);
    if (mapped > 1.0) {
        let n = f.normal;
        let s = mapping_signs(n);
        let dominant = mapping_axis(n);
        let w = terrain_biplanar(mapping_weights(n, mapped - 1.0), dominant);
        let dx = dpdx(f.object);
        let dy = dpdy(f.object);
        var planes = mapping_planes(f.object, s);
        var gx = mapping_planes(dx, s);
        var gy = mapping_planes(dy, s);
        o.layers.albedo = w.y * top.albedo;
        o.layers.orm = w.y * top.orm;
        normal = w.y * normal;
        for (var k = 0u; k < 3u; k += 2u) {
            if (w[k] == 0.0) {
                continue;
            }
            let t = tangent_along(mapping_tangent(k, s), geometric);
            let bt = tangent_along(mapping_bitangent(k), geometric);
            if (k == dominant) {
                o.layers.frame = Frame(t, bt, false);
            }
            let side = terrain_tile_whole(b, planes[k] + f.uv.xy, gx[k], gy[k], cols);
            o.layers.albedo += w[k] * side.albedo;
            o.layers.orm += w[k] * side.orm;
            normal += w[k] * (t * side.normal.x + bt * side.normal.y + geometric * side.normal.z);
        }
    }
#endif
    let variation = terrain_macro(f.ground);
    o.layers.albedo = vec4f(o.layers.albedo.rgb * variation.rgb, o.layers.albedo.a);
    o.layers.orm.g *= variation.a;
    o.layers.normal = select(geometric, normalize(normal), dot(normal, normal) > 1e-12);
    return o;
}

struct PaletteTexel {
    albedo: vec3f,
    ormh: vec4f,
    normal: vec3f,
};

// The palette slices of a fragment of a tile of a Terrain with a biome and their weights.
struct PaletteControl {
    ids: vec4u,
    w: vec4f,
};

// The control of a fragment at one level from the cell of its slot in the control atlas
// (gpu_terrain_resolve.c): the four ids of the cell it is in and the weights of the cell, sampled
// between the texel centers of the cell so the filter never reaches another cell. Weights of
// the empty slots of a cell are 0.
fn terrain_control_level(origin: vec2f, ids: vec2f, cells: u32, cell: f32, uv: vec2f)
    -> PaletteControl {
    let q = uv * f32(cells);
    let c = min(vec2u(max(q, vec2f(0.0))), vec2u(cells - 1u));
    let local = clamp(q - vec2f(c), vec2f(0.0), vec2f(1.0));
    let dims = vec2f(textureDimensions(blend_mask));
    let at = origin + vec2f(c) * (cell + 1.0) + vec2f(0.5) + local * cell;
    let t = textureSampleLevel(blend_mask, material_sampler, at / dims, 0.0).rgb;
    var o: PaletteControl;
    o.ids = vec4u(round(textureLoad(blend_mask, vec2u(ids) + c, 0) * 255.0));
    o.w = vec4f(t, max(1.0 - t.x - t.y - t.z, 0.0));
    o.w = select(o.w, vec4f(0.0), o.ids == vec4u(255u));
    return o;
}

// The control of a fragment of a tile of a Terrain with a biome: that of its tile, merged by id
// with that of the next coarser level by the morph factor of the fragment, as the vertex stage
// morphs the grid. Of the merged slices the four that weigh the most are kept less the weight of
// the fifth, so a slice fades out continuously as it leaves the four.
// Where the control of the tile of a fragment of a Terrain with a biome is in the control
// atlas: the weights and ids of its cells and of those of the next coarser level, the place of
// the fragment in the tile and its morph factor.
struct ControlPlace {
    origin: vec2f,
    fine_at: vec2f,
    coarse_at: vec2f,
    cells: u32,
    cell: f32,
    uv: vec2f,
    k: f32,
};

fn terrain_control_place(f: TerrainOut) -> ControlPlace {
    var o: ControlPlace;
    o.cells = max(blending.terrain & 0x1FFu, 2u);
    o.cell = f32((blending.terrain >> 9u) & 0x7Fu);
    let columns = max(blending.terrain >> 16u, 1u);
    let coarse = o.cells / 2u;
    let side = u32(o.cell) + 1u;
    let ids = o.cells + coarse;
    let width = side * o.cells + max(side * coarse, ids);
    let height = max(side * o.cells, side * coarse + o.cells);
    let slot = f.tile.x;
    o.origin = vec2f(f32((slot % columns) * width), f32((slot / columns) * height));
    o.uv = clamp(f.uv.zw, vec2f(0.0), vec2f(1.0));
    o.k = terrain_fragment_morph(f, o.uv);
    o.fine_at = o.origin + vec2f(f32(side * o.cells), f32(side * coarse));
    o.coarse_at = o.origin + vec2f(f32(side * o.cells), 0.0);
    return o;
}

fn terrain_control_fine(p: ControlPlace) -> PaletteControl {
    return terrain_control_level(p.origin, p.fine_at, p.cells, p.cell, p.uv);
}

fn terrain_control_coarse(p: ControlPlace) -> PaletteControl {
    return terrain_control_level(p.coarse_at, p.fine_at + vec2f(f32(p.cells), 0.0),
        p.cells / 2u, p.cell, p.uv);
}

fn terrain_control(f: TerrainOut) -> PaletteControl {
    var o: PaletteControl;
    o.ids = vec4u(0u);
    o.w = vec4f(1.0, 0.0, 0.0, 0.0);
    if ((blending.flags & BLEND_MASKED) == 0u) {
        return o;
    }
    let p = terrain_control_place(f);
    let k = p.k;
    if (k <= 0.0) {
        o = terrain_control_fine(p);
    } else {
        o = terrain_control_coarse(p);
    }
    if (k <= 0.0 || k >= 1.0) {
        o.ids = min(o.ids, vec4u(63u));
        return o;
    }
    let fine = terrain_control_fine(p);
    var mids: array<u32, 8>;
    var mw: array<f32, 8>;
    var n = 0u;
    for (var i = 0u; i < 8u; i++) {
        let id = select(o.ids[i & 3u], fine.ids[i & 3u], i < 4u);
        let w = select(o.w[i & 3u] * k, fine.w[i & 3u] * (1.0 - k), i < 4u);
        if (w <= 0.0) {
            continue;
        }
        var j = 0u;
        while (j < n && mids[j] != id) {
            j++;
        }
        if (j == n) {
            mids[n] = id;
            mw[n] = 0.0;
            n++;
        }
        mw[j] += w;
    }
    var fifth = 0.0;
    var r: PaletteControl;
    r.ids = vec4u(0u);
    r.w = vec4f(0.0);
    for (var s = 0u; s < 5u; s++) {
        var best = 0u;
        var top = -1.0;
        for (var j = 0u; j < n; j++) {
            if (mw[j] > top) {
                top = mw[j];
                best = j;
            }
        }
        if (top <= 0.0) {
            break;
        }
        if (s < 4u) {
            r.ids[s] = min(mids[best], 63u);
            r.w[s] = top;
        } else {
            fifth = top;
        }
        mw[best] = -1.0;
    }
    r.w = max(r.w - vec4f(fifth), vec4f(0.0));
    let sum = r.w.x + r.w.y + r.w.z + r.w.w;
    r.w = select(vec4f(1.0, 0.0, 0.0, 0.0), r.w / sum, sum > 0.0);
    return r;
}

fn terrain_palette_drop(w: vec4f) -> vec4f {
    let sum = w.x + w.y + w.z + w.w;
    if (!(sum > 0.0)) {
        return vec4f(1.0, 0.0, 0.0, 0.0);
    }
    let n = w / sum;
    let kept = select(n, vec4f(0.0), n < vec4f(1.0 / 256.0));
    return kept / max(kept.x + kept.y + kept.z + kept.w, 1e-6);
}

fn terrain_palette_texel(s: u32, at: vec2f, gx: vec2f, gy: vec2f) -> PaletteTexel {
    let flags = blending.materials[s].flags;
    var o: PaletteTexel;
    o.albedo = textureSampleGrad(blend_albedo, material_sampler, at, s, gx, gy).rgb;
    o.ormh = textureSampleGrad(blend_orm, material_sampler, at, s, gx, gy);
    if ((flags & MATERIAL_HEIGHT) == 0u) {
        o.ormh.a = 0.5;
    }
    let xy = textureSampleGrad(blend_normal, material_sampler, at, s, gx, gy).xy * 2.0 - 1.0;
    o.normal = vec3f(xy, sqrt(max(1.0 - dot(xy, xy), 0.0)));
    return o;
}

fn terrain_palette_hex(s: u32, p: vec2f, gx: vec2f, gy: vec2f, tiling: f32, rotation: f32)
    -> PaletteTexel {
    let t = hex_tiles(p, tiling, rotation);
    var o: PaletteTexel;
    o.albedo = vec3f(0.0);
    o.ormh = vec4f(0.0);
    o.normal = vec3f(0.0);
    var sum = 0.0;
    for (var k = 0u; k < 3u; k++) {
        if (t.w[k] <= 0.0) {
            continue;
        }
        let c = terrain_palette_texel(s, t.at[k], hex_turn(gx, t.turn[k]),
            hex_turn(gy, t.turn[k]));
        let h = t.w[k] * mix(1.0, dot(c.albedo, HEX_LUMA), HEX_LUMINANCE);
        o.albedo += h * c.albedo;
        o.ormh += h * c.ormh;
        o.normal += h * hex_normal(c.normal, t.turn[k]);
        sum += h;
    }
    let inv = 1.0 / max(sum, 1e-6);
    o.albedo *= inv;
    o.ormh *= inv;
    o.normal *= inv;
    return o;
}

fn terrain_palette_side(s: u32, p: vec3f, dx: vec3f, dy: vec3f, t: vec3f, geometric: vec3f)
    -> PaletteTexel {
    let scale = blending.materials[s].scale;
    let uv = vec2f(dot(p, t), -p.y) * scale;
    let gx = vec2f(dot(dx, t), -dx.y) * scale;
    let gy = vec2f(dot(dy, t), -dy.y) * scale;
    var o = terrain_palette_texel(s, uv, gx, gy);
    let tangent = tangent_along(t, geometric);
    let bitangent = tangent_along(vec3f(0.0, 1.0, 0.0), geometric);
    o.normal = tangent * o.normal.x + bitangent * o.normal.y + geometric * o.normal.z;
    return o;
}

@diagnostic(off, derivative_uniformity)
fn terrain_palette_layers(f: TerrainOut, geometric: vec3f) -> TerrainLayers {
    let control = terrain_control(f);
    let ids = control.ids;
    var w = max(control.w, vec4f(0.0));
    for (var k = 1u; k < 4u; k++) {
        for (var j = 0u; j < k; j++) {
            if (ids[j] == ids[k] && w[k] > 0.0) {
                w[j] += w[k];
                w[k] = 0.0;
            }
        }
    }
    w = terrain_palette_drop(w);
    let pair = terrain_pair(w);
    let px = dpdx(f.ground);
    let py = dpdy(f.ground);
    let p3 = vec3f(f.ground.x, f.height, f.ground.y);
    let dx3 = vec3f(px.x, dpdx(f.height), px.y);
    let dy3 = vec3f(py.x, dpdy(f.height), py.y);
    let tangent = tangent_along(vec3f(1.0, 0.0, 0.0), geometric);
    let bitangent = tangent_along(vec3f(0.0, 0.0, -1.0), geometric);
    var sides = pow(abs(geometric), vec3f(4.0));
    sides = sides / max(sides.x + sides.y + sides.z, 1e-6);
    sides = select(sides, vec3f(0.0), sides < vec3f(0.02));
    sides = sides / max(sides.x + sides.y + sides.z, 1e-6);
    var reach = -1e9;
    for (var k = 0u; k < 4u; k++) {
        if (w[k] > 0.0) {
            reach = max(reach, 1.0 + blending.materials[ids[k]].height_bias + w[k]);
        }
    }
    var albedo = vec3f(0.0);
    var orm = vec3f(0.0);
    var normal = vec3f(0.0);
    var height = 0.0;
    var amount = 0.0;
    var patches = 0.0;
    var total = 0.0;
    for (var k = 0u; k < 4u; k++) {
        if (w[k] <= 0.0) {
            continue;
        }
        let s = ids[k];
        let m = blending.materials[s];
        let v = unpack4x8unorm(m.variation);
        let at = f.ground * m.scale;
        var t: PaletteTexel;
        if ((k == pair.a || k == pair.b) && v.x > 0.0) {
            t = terrain_palette_hex(s, at, px * m.scale, py * m.scale, v.x, v.y);
        } else {
            t = terrain_palette_texel(s, at, px * m.scale, py * m.scale);
        }
        t.normal = tangent * t.normal.x + bitangent * t.normal.y + geometric * t.normal.z;
        if ((m.flags & MATERIAL_TRIPLANAR) != 0u && sides.y < 1.0) {
            t.albedo *= sides.y;
            t.ormh *= sides.y;
            t.normal *= sides.y;
            if (sides.x > 0.0) {
                let a = terrain_palette_side(s, p3, dx3, dy3,
                    vec3f(0.0, 0.0, -sign(geometric.x)), geometric);
                t.albedo += sides.x * a.albedo;
                t.ormh += sides.x * a.ormh;
                t.normal += sides.x * a.normal;
            }
            if (sides.z > 0.0) {
                let a = terrain_palette_side(s, p3, dx3, dy3,
                    vec3f(sign(geometric.z), 0.0, 0.0), geometric);
                t.albedo += sides.z * a.albedo;
                t.ormh += sides.z * a.ormh;
                t.normal += sides.z * a.normal;
            }
        }
        let shaped = w[k] * exp(max(m.sharpness * (t.ormh.a + m.height_bias + w[k] - reach),
            -80.0));
        albedo += shaped * t.albedo;
        orm += shaped * t.ormh.rgb;
        normal += shaped * t.normal;
        height += shaped * t.ormh.a;
        amount += shaped * v.z;
        patches += shaped * m.macro_scale;
        total += shaped;
    }
    let inv = 1.0 / max(total, 1e-30);
    albedo *= inv;
    orm *= inv;
    height *= inv;
    amount *= inv;
    patches *= inv;
    let variation = terrain_macro_at(f.ground, amount, patches);
    var o: TerrainLayers;
    o.low = 1.0 - height;
    o.layers.emissive = vec3f(1.0);
    o.layers.frame = Frame(tangent, bitangent, false);
    o.layers.albedo = vec4f(albedo * variation.rgb, 1.0);
    o.layers.orm = vec3f(orm.r, orm.g * variation.a, orm.b);
    o.layers.normal = select(geometric, normalize(normal), dot(normal, normal) > 1e-12);
    return o;
}

// The layers of a fragment of the TextureBlend of a terrain, weighed by its masks: the two layers
// that weigh the most, shaped by their heights on the dominant projection. With a triplanar
// mapping the dominant projection and the next one blend as the triplanar mapping of one set of
// textures does; else one projection, the mapping or the UVs.
@diagnostic(off, derivative_uniformity)
fn terrain_blend_layers(f: TerrainOut, geometric: vec3f) -> TerrainLayers {
    if ((blending.flags & BLEND_TILES) != 0u) {
        return terrain_tile_layers(f, geometric);
    }
    if (TERRAIN_PALETTE) {
        return terrain_palette_layers(f, geometric);
    }
    let mapped = tf_mapped(f);
    let pair = terrain_pair(blend_weights(terrain_mask(f), blending));
    let variation = terrain_variation(f);
    var o: TerrainLayers;
    o.low = 0.0;
    o.layers.albedo = vec4f(0.0);
    o.layers.emissive = vec3f(1.0);
    o.layers.orm = vec3f(0.0);
#ifdef BOX_TRIPLANAR
    if (mapped > 1.0) {
        let strata = terrain_strata(f);
        let object = f.object + vec4f(0.0, strata.lift, 0.0, 0.0);
        let dx = dpdx(object);
        let dy = dpdy(object);
        let n = f.normal;
        let s = mapping_signs(n);
        let dominant = mapping_axis(n);
        let w = terrain_biplanar(mapping_weights(n, mapped - 1.0), dominant);
        var planes = mapping_planes(object, s);
        var gx = mapping_planes(dx, s);
        var gy = mapping_planes(dy, s);
        let lw = terrain_pair_heights(pair, planes[dominant] + f.uv.xy, gx[dominant],
            gy[dominant]);
        var normal = vec3f(0.0);
        for (var k = 0u; k < 3u; k++) {
            if (w[k] == 0.0) {
                continue;
            }
            let tangent = tangent_along(mapping_tangent(k, s), geometric);
            let bitangent = tangent_along(mapping_bitangent(k), geometric);
            if (k == dominant) {
                o.layers.frame = Frame(tangent, bitangent, false);
            }
            let b = terrain_pair_sample(pair, lw, planes[k] + f.uv.xy, gx[k], gy[k],
                strata.tint);
            o.layers.albedo += w[k] * b.albedo;
            o.layers.orm += w[k] * b.orm;
            let m = b.normal;
            normal += w[k] * (tangent * m.x + bitangent * m.y + geometric * m.z);
        }
        o.layers.albedo = vec4f(o.layers.albedo.rgb * variation, o.layers.albedo.a);
        o.layers.normal = select(geometric, normalize(normal), dot(normal, normal) > 1e-12);
        return o;
    }
#endif

    var uv = f.uv.xy;
    if (mapped != 0.0) {
        uv = mapping_uv(f.object, f.normal, f.uv.xy);
    }
    let gx = dpdx(uv);
    let gy = dpdy(uv);
    let lw = terrain_pair_heights(pair, uv, gx, gy);
    let b = terrain_pair_sample(pair, lw, uv, gx, gy, vec3f(1.0));
    o.layers.albedo = vec4f(b.albedo.rgb * variation, b.albedo.a);
    o.layers.orm = b.orm;
    o.layers.frame = cotangent_frame_grad(geometric, dpdx(f.world), dpdy(f.world), gx, gy);
    o.layers.normal = perturb(geometric, o.layers.frame, b.normal);
    o.low = terrain_pair_low(pair, lw, uv, gx, gy);
    return o;
}

// The layers of a fragment of a terrain without a TextureBlend: its PbrTextures with a triplanar
// mapping, one projection or the UVs.
@diagnostic(off, derivative_uniformity)
fn terrain_plain_layers(f: TerrainOut, geometric: vec3f) -> Layers {
    let mapped = tf_mapped(f);
#ifdef BOX_TRIPLANAR
    if (mapped > 1.0) {
        return triplanar_layers(f.object, f.normal, f.uv.xy, vec2f(0.0), mapped - 1.0,
            vec4f(0.0, 0.0, 0.0, 1.0), geometric, mat3x2f());
    }
#endif

    var uv = f.uv.xy;
    if (mapped != 0.0) {
        uv = mapping_uv(f.object, f.normal, f.uv.xy);
    }
    var o: Layers;
    o.albedo = textureSample(albedo_map, material_sampler, uv);
    o.emissive = textureSample(emissive_map, material_sampler, uv).rgb;
    o.orm = textureSample(orm_map, material_sampler, uv).rgb;
    let m = textureSample(normal_map, material_sampler, uv).xyz * 2.0 - 1.0;
    o.frame = cotangent_frame(geometric, f.world, uv);
    o.normal = perturb(geometric, o.frame, m);
    return o;
}

// The surface of a fragment of a tile (mesh_shade.wgsl).
fn surface_of(f: TerrainOut, geometric: vec3f, layers: Layers) -> Surface {
    let mr = tf_metallic_roughness(f);
    var s: Surface;
    s.albedo = f.color.rgb * layers.albedo.rgb;
    s.alpha = f.color.a * layers.albedo.a;
    s.metallic = clamp(mr.x * layers.orm.b, 0.0, 1.0);
    s.roughness = clamp(mr.y * layers.orm.g, MIN_ROUGHNESS, 1.0);
    s.occlusion = layers.orm.r;
    s.emissive = tf_emissive(f) * layers.emissive;
    s.normal = layers.normal;
    s.geometric = geometric;
    s.shade = 0.0;
    return s;
}

#ifdef BOX_TEXTURE_LAYERS
fn terrain_layers_first() -> u32 {
    return select(blending.count, 0u, TERRAIN_PALETTE);
}

// The surface after the TextureLayers of the terrain, whose maps are slices of maps from first.
fn layered(f: TerrainOut, s: Surface, maps: texture_2d_array<f32>, first: u32, low: f32)
    -> Surface {
    var o = s;
    let l = apply_layers_at(maps, first, f.world, f.uv.xy, LayerSurface(s.albedo, s.metallic,
        s.roughness, s.occlusion, s.normal, s.geometric, low));
    o.albedo = l.albedo;
    o.metallic = l.metallic;
    o.roughness = l.roughness;
    o.occlusion = l.occlusion;
    o.normal = l.normal;
    return o;
}
#endif

// Roughness from which a terrain fragment starts to take its indirect specular light from the
// ambient light toward its normal, and from which it takes all of it: so rough a surface
// reflects its whole hemisphere, which the reflection probes and the environment add little to.
const TERRAIN_ROUGH_START: f32 = 0.75;
const TERRAIN_ROUGH_END: f32 = 0.9;

// The indirect light of a terrain fragment (indirect_light) for mesh_shade.wgsl, with the
// specular light of a rough one faded into its diffuse light (TERRAIN_ROUGH_START), which a
// fragment that takes all of it reads no probe for.
fn surface_indirect(world: vec3f, n: vec3f, spec: vec3f, roughness: f32, cluster: u32)
    -> Indirect {
    let rough = smoothstep(TERRAIN_ROUGH_START, TERRAIN_ROUGH_END, roughness);
    if (rough >= 1.0 && !view_samples_volume()) {
        let ambient = view_ambient(n);
        return Indirect(ambient, ambient);
    }

    var e = indirect_light(world, n, spec, roughness, cluster);
    e.specular = mix(e.specular, e.diffuse, rough);
    return e;
}

// The surface of a fragment shaded in full, faded toward the surface of its bake by how far the
// bake stands in for it (terrain_bake_far), and lit by the sun and the ambient occlusion its
// heights let through, less so on steep faces (TERRAIN_BAKE_STEEP). The bake is read after the
// material, so nothing of it stays live while the material is shaded.
fn terrain_baked_mix(near: Surface, f: TerrainOut, geometric: vec3f, far: f32) -> Surface {
    var s = near;
    let light = terrain_bake_light(f);
    if (light.w == 0.0) {
        return s;
    }
    if (far > 0.0) {
        let baked = terrain_bake_material(f);
        s.albedo = mix(s.albedo, baked.albedo, far);
        s.roughness = mix(s.roughness, clamp(baked.roughness, MIN_ROUGHNESS, 1.0), far);
        s.metallic = mix(s.metallic, baked.metallic, far);
        s.occlusion = mix(s.occlusion, baked.occlusion, far);
        s.normal = normalize(mix(s.normal, baked.normal, far));
    }
    let flat = smoothstep(TERRAIN_BAKE_STEEP, TERRAIN_BAKE_FLAT, geometric.y);
    s.occlusion *= mix(1.0, light.y, flat);
    s.shade = (1.0 - light.x) * flat;
    return s;
}

// Roughness of the canopy of a grass far field where it starts and far beyond, where its blades
// are much smaller than a pixel and their highlights average out, and the distance in units of
// the distance the blades end at over which it goes from one to the other.
const TERRAIN_GRASS_ROUGH_NEAR: f32 = 0.9;
const TERRAIN_GRASS_ROUGH_FAR: f32 = 1.0;
const TERRAIN_GRASS_ROUGH_REACH: f32 = 8.0;

// How far the filtered normal of the canopy leans from the normal of the ground toward up: the
// blades stand upright on a slope.
const TERRAIN_GRASS_UPRIGHT: f32 = 0.35;

// How far the filtered normal of the canopy seen at a grazing angle turns toward the eye: the eye
// sees the faces of the blades, not the ground, so the canopy keeps the sheen of the blades
// rather than the mirror of the sky a flat ground shows at grazing angles.
const TERRAIN_GRASS_FACING: f32 = 0.6;

// Ambient occlusion and share of the sun that reaches the canopy seen from straight above, into
// the shade between the blades and toward their roots, and at grazing angles, where the eye sees
// more of the tips: the mean of the occlusion and shadow along the blades (grass.wgsl).
const TERRAIN_GRASS_OCCLUSION: vec2f = vec2f(0.6, 0.3);
const TERRAIN_GRASS_SUN: vec2f = vec2f(0.7, 0.55);

// Share of the tip color in the color of the canopy seen from straight above and at grazing
// angles, where the eye sees the tips of more blades.
const TERRAIN_GRASS_TIPS_TOP: f32 = 0.5;
const TERRAIN_GRASS_TIPS_GRAZING: f32 = 0.7;

// Change of the brightness of the canopy per radian its blades lean beyond the mean lean of the
// wind, so a gust that bends them over shows their lighter faces, and the least brightness.
const TERRAIN_GRASS_SHEEN: f32 = 0.45;
const TERRAIN_GRASS_SHEEN_MIN: f32 = 0.6;

// Least cosine of the angle between the eye and the ground the cover of the canopy takes.
const TERRAIN_GRASS_GRAZING: f32 = 0.05;

// Brightness of the canopy of a grass far field at a local world x and z in the wave of the
// wind (grass_wind_wave), the wave the blades bend with: brighter where a gust bends the blades
// further than the mean lean of the wind, more so where they lean away from the eye, darker in
// the lull behind it. 1 in a calm.
fn terrain_grass_wind(xz: vec2f, v: vec3f) -> f32 {
    let w = GrassWind(blending.grass_wind_field, blending.grass_wind_strength,
        blending.grass_wind_time);
    if (w.strength.x <= 0.0) {
        return 1.0;
    }
    let wave = grass_wind_wave(xz, w);
    let strength = length(wave.xy);
    let lean = grass_wind_lean(strength) - grass_wind_lean(w.strength.x / GRASS_WIND_FULL);
    let along = select(vec2f(0.0), wave.xy / max(strength, 1e-6), strength > 1e-6);
    let flat = -v.xz;
    let away = dot(along, flat * inverseSqrt(max(dot(flat, flat), 1e-12)));
    return max(1.0 + TERRAIN_GRASS_SHEEN * lean * mix(0.6, 1.0, away * 0.5 + 0.5),
        TERRAIN_GRASS_SHEEN_MIN);
}

// The share of the density of the far field of the Grass on the materials of a control
// (BlendMaterial.grass).
fn terrain_control_grass(c: PaletteControl) -> f32 {
    var share = 0.0;
    for (var k = 0u; k < 4u; k++) {
        share += c.w[k] * blending.materials[min(c.ids[k], 63u)].grass;
    }
    return share;
}

// The share of the density of the far field of the Grass on the materials of a fragment of a
// tile of a Terrain with a biome, that of its tile blended to that of the next coarser level by
// its morph factor.
fn terrain_grass_share(f: TerrainOut) -> f32 {
    if ((blending.flags & BLEND_MASKED) == 0u) {
        return blending.materials[0].grass;
    }
    let p = terrain_control_place(f);
    var share = terrain_control_grass(terrain_control_fine(p));
    if (p.k > 0.0) {
        share = mix(share, terrain_control_grass(terrain_control_coarse(p)), min(p.k, 1.0));
    }
    return share;
}

// The surface of a fragment of a terrain tile under the far field of the Grass on the terrain
// (BlendUniforms.grass_*): where the mask channel of the Grass, or on a terrain with a biome the
// shares of its materials (BlendMaterial.grass), has density it fades in over the
// distances where the blades thin out and shrink away, by the distance to the eye as the blades
// fade, so the edge of the blades never shows as a ring. The canopy covers the share of the
// ground the blades cover from above, more of it at grazing angles, where the eye sees more
// blade and less soil, and less where the density and the height of the variation are lower.
// It takes the colors of the blades with the variation over the world (grass_field.wgsl) at the
// absolute place of the fragment, a filtered normal, a rough specular that roughens with
// distance, the occlusion between the blades and the brightness of the waves of the wind.
fn terrain_grass(f: TerrainOut, near: Surface, geometric: vec3f, covered: f32) -> Surface {
    var s = near;
    if (blending.grass_config.y == 0u || view.lights.z > 1u) {
        return s;
    }
    let span = blending.grass_range;
    let to_eye = view.camera.xyz - f.world;
    let d = length(to_eye);
    let fade = smoothstep(span.x, max(span.y, span.x + 1e-3), d);
    if (fade <= 0.0) {
        return s;
    }
    var density = 1.0;
    let channel = blending.grass_config.x;
    if (blending.grass_config.z != 0u) {
        density = saturate(terrain_grass_share(f));
    } else if (channel != 0u && (blending.flags & BLEND_MASKED) != 0u) {
        density = saturate(terrain_mask(f)[min(channel - 1u, 3u)]);
    }
    if (density <= 0.0) {
        return s;
    }

    let v = to_eye / max(d, 1e-6);
    let o = render_origin(view.origin);
    let xz = f.world.xz + vec2f(o.whole.xz) + o.rest.xz;
    let variation = grass_field_variation(xz, blending.grass_base.w);
    let ndv = max(dot(geometric, v), TERRAIN_GRASS_GRAZING);
    let gaps = 1.0 - blending.grass_tip.w;
    let top = 1.0 - pow(gaps, density * variation.w * mix(0.7, 1.0, density));
    let cover = 1.0 - pow(1.0 - top, 1.0 / ndv);
    let k = fade * cover * (1.0 - saturate(covered));
    let grazing = 1.0 - ndv;
    let tips = mix(TERRAIN_GRASS_TIPS_TOP, TERRAIN_GRASS_TIPS_GRAZING, grazing);
    let color = mix(blending.grass_base.rgb, blending.grass_tip.rgb, tips) * variation.rgb *
        terrain_grass_wind(f.world.xz, v);
    let upright = normalize(mix(geometric, vec3f(0.0, 1.0, 0.0), TERRAIN_GRASS_UPRIGHT));
    let facing = normalize(mix(upright, v, TERRAIN_GRASS_FACING * grazing * grazing));
    let rough = mix(TERRAIN_GRASS_ROUGH_NEAR, TERRAIN_GRASS_ROUGH_FAR,
        saturate(d / max(span.z * TERRAIN_GRASS_ROUGH_REACH, 1e-3)));
    s.albedo = mix(s.albedo, color, k);
    s.metallic = mix(s.metallic, 0.0, k);
    s.roughness = mix(s.roughness, rough, k);
    let occlusion = mix(TERRAIN_GRASS_OCCLUSION.x, TERRAIN_GRASS_OCCLUSION.y, grazing);
    let sun = mix(TERRAIN_GRASS_SUN.x, TERRAIN_GRASS_SUN.y, grazing);
    s.occlusion *= mix(1.0, occlusion, k);
    s.shade = 1.0 - (1.0 - s.shade) * mix(1.0, sun, k);
    s.emissive *= 1.0 - k;
    s.normal = normalize(mix(s.normal, facing, k));
    return s;
}

fn terrain_lit(f: TerrainOut, shaded: Surface) -> vec4f {
#ifdef BOX_DRAW_RANGE
    if (!range_keeps(f.extra >> 16u, f.pos.xy)) {
        discard;
    }
#endif
#ifdef BOX_PLANET_LIGHT
    fragment_planet = (f.extra >> 8u) & 0xFFu;
#endif
    var s = shaded;
    s.occlusion = min(s.occlusion, view_occlusion(f.pos));
    let v = normalize(view.camera.xyz - f.world);
    let reflected = shade(s, v, f.world);
    var color = reflected.diffuse + reflected.specular;
#ifdef BOX_AERIAL
    if (view.aerial.w > 0.0) {
        color = aerial_perspective(color, 1.0, f.pos, f.world);
    }
#endif

    return vec4f(color, 1.0);
}

// A tile with a bake atlas shades from its bake alone where a bake texel is no smaller than a
// pixel, in full and faded into the bake below that, and lit by the sun and the ambient
// occlusion of its heights either way (terrain_baked_mix). The far field of a Grass on the
// terrain covers either (terrain_grass); the bake holds the ground without it.
@fragment fn fs_terrain(f: TerrainOut) -> @location(0) vec4f {
    let geometric = normalize(f.normal);
    let far = terrain_bake_far(f);
    let alone = far >= 1.0 && terrain_bake_light(f).w != 0.0;
    var s: Surface;
    var covered = 0.0;
    if (alone) {
        let baked = terrain_bake_material(f);
        var layers: Layers;
        layers.albedo = vec4f(1.0);
        layers.emissive = vec3f(1.0);
        layers.orm = vec3f(1.0);
        layers.normal = baked.normal;
        s = surface_of(f, geometric, layers);
        s.albedo = baked.albedo;
        s.roughness = clamp(baked.roughness, MIN_ROUGHNESS, 1.0);
        s.metallic = baked.metallic;
        s.occlusion = baked.occlusion;
    } else {
        let b = terrain_blend_layers(f, geometric);
        s = surface_of(f, geometric, b.layers);
#ifdef BOX_TEXTURE_LAYERS
        if (layers_reach(f.world.y, layers_ground(f.world))) {
            s = layered(f, s, blend_heights, terrain_layers_first(), b.low);
            covered = layers_covered;
        }
#endif
    }
    let near = select(far, 0.0, alone);
    if (near > 0.0 || alone) {
        covered = mix(covered, terrain_bake_light(f).z, select(near, 1.0, alone));
    }
    return terrain_lit(f, terrain_grass(f,
        terrain_baked_mix(s, f, geometric, near), geometric, covered));
}

@fragment fn fs_terrain_plain(f: TerrainOut) -> @location(0) vec4f {
    let geometric = normalize(f.normal);
    var s = surface_of(f, geometric, terrain_plain_layers(f, geometric));
#ifdef BOX_TEXTURE_LAYERS
    s = layered(f, s, layer_maps, 0u, 0.0);
#endif
    return terrain_lit(f, s);
}

// What a bake writes into the layers of the bake atlas of a terrain grid mesh.
struct TerrainBakeOut {
    @location(0) albedo: vec4f,
    @location(1) normal: vec4f,
    @location(2) light: vec4f,
};

// The vertex stage of a bake: the tile placed as vs_terrain places it, at the morph of its cell,
// drawn top down into the cell with the texels at the ends of a row on its edges, the vertices on
// its edges moved out by half a texel so those texels are covered.
@vertex fn vs_terrain_bake(v: VertexIn) -> TerrainOut {
    let bake = terrain_bake_params;
    terrain_forced_morph = bake.cell.w;
    terrain_pad = bake.tile.w;
    var o = terrain_vertex_out(v);
    let texels = bake.cell.z;
    let px = vec2f(0.5) + terrain_grid / (bake.grid.w - 1.0) * (texels - 1.0);
    o.pos = vec4f(px.x / texels * 2.0 - 1.0, 1.0 - px.y / texels * 2.0, 0.5, 1.0);
    o.tile.y = pack2x16float(vec2f(0.0));
    o.tile.z = pack2x16float(select(vec2f(60000.0, 65000.0), vec2f(-2.0, -1.0),
        bake.cell.w > 0.5));
    return o;
}

// The fragment stage of a bake: the material of the texel as fs_terrain shades it in full, on
// the normal of the Catmull-Rom heights of the tile, with the light of the sun and the ambient
// occlusion the heights of the terrain let through.
@fragment fn fs_terrain_bake(f: TerrainOut) -> TerrainBakeOut {
    let bake = terrain_bake_params;
    let texels = bake.cell.z;
    let rough = bake.cell.w > 0.5;
    let uv = clamp((f.pos.xy - bake.cell.xy - vec2f(0.5)) / (texels - 1.0), vec2f(0.0),
        vec2f(1.0));
    let g = uv * terrain_bake_steps();
    let geometric = terrain_smooth_normal(g, rough);
    let b = terrain_blend_layers(f, geometric);
    var s = surface_of(f, geometric, b.layers);
    var covered = 0.0;
#ifdef BOX_TEXTURE_LAYERS
    s = layered(f, s, blend_heights, terrain_layers_first(), b.low);
    covered = layers_covered;
#endif
    let h = terrain_smooth(g, rough);
    let p = bake.tile.xy + uv * bake.tile.z;
    let texel = terrain_bake_meters() / (texels - 1.0);
    var o: TerrainBakeOut;
    o.albedo = vec4f(sqrt(clamp(s.albedo, vec3f(0.0), vec3f(1.0))),
        clamp(s.occlusion, 2.0 / 255.0, 1.0));
    o.normal = vec4f(s.normal.x * 0.5 + 0.5, s.normal.z * 0.5 + 0.5, s.roughness, s.metallic);
    o.light = vec4f(terrain_bake_sun(p, h, texel), terrain_bake_ao(p, h, texel), covered, 1.0);
    return o;
}
