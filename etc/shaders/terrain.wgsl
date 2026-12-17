// Forward pass and depth prepass of the tiles of a Terrain (box.terrain), which always draw with
// this shader with the terrain shader features of their scene
// (Scene.terrain): texture_blend, triplanar and texture_layers. A tile reads the values of
// its surface from the surface stream (TerrainTileParams), its heights from the surface assets
// of the grid mesh, and passes on only what its fragments read (TerrainOut). The fragments are
// lit as the mesh shader lights them: a GGX specular and a Lambert diffuse lobe.
//
// fs_terrain shades a terrain with a biome from its material cache (gpu_blending.cache.c): pages
// of the material of the palette baked in the frame of the terrain at levels of texels doubling
// in size, which a fragment reads at the level of its footprint through the page table, and
// from the field atlas of its tile the light of the heights and what the far field of a Grass
// on the terrain reads (terrain_grass). fs_terrain_plain shades the PbrTextures of a terrain
// without a biome, with BOX_TEXTURE_LAYERS its TextureLayers. vs_terrain_page and
// fs_terrain_page bake the pages, vs_terrain_bake and fs_terrain_bake the field of a tile into
// its cell of the field atlas of the grid mesh (box_gpu_terrain_bake) and fs_terrain_wind the
// gust bands of the wind the far field takes its waves from.
#include "include/mesh_common.wgsl"
#include "include/mesh_indirect.wgsl"
#include "include/mesh_direct.wgsl"
#include "include/mesh_surface.wgsl"
#include "include/blend_group.wgsl"
#include "include/mesh_shade.wgsl"
#include "include/terrain_bake.wgsl"
#include "include/grass_field.wgsl"
#include "include/grass_wind.wgsl"
#include "include/hex_tiling.wgsl"
#ifdef BOX_TEXTURE_LAYERS
#include "include/mesh_layers.wgsl"
#endif

// The field atlas of the grid mesh of a terrain blend (gpu_terrain.c), blending.bake describing
// it: layer 0 the light of the sun the heights let through, their ambient occlusion, 0 and 1
// where the cell is baked, layer 1 the share of the density of
// each Grass on the terrain, layer 2 the dry, lush and tall patches of the grass variation
// (grass_field_variation). The cell of slot s is s % columns across and s / columns down, the
// field of the tile at its left and that of the next coarser level, half the intervals, right of
// it.
@group(1) @binding(18) var terrain_bake: texture_2d_array<f32>;

// The pages of the material cache hold the layers of the palette (terrain_palette_layers), in the
// maps of a palette: terrain_pages the albedo at half its value, terrain_page_normal x and y of
// the normal in the tangent frame of the terrain as n * 0.5 + 0.5, in red and alpha where pool.w
// is 1, and terrain_page_ormh the occlusion, the factor of the roughness at half its value, the
// factor of the metallic and with BOX_TEXTURE_LAYERS the height the TextureLayers settle in
// below. A page has TERRAIN_PAGE texels and a border of pool.x texels on each side; page p is
// p % pool.y across and p / pool.y down.
@group(1) @binding(19) var terrain_pages: texture_2d<f32>;
@group(1) @binding(20) var terrain_page_normal: texture_2d<f32>;
@group(1) @binding(23) var terrain_page_ormh: texture_2d<f32>;

// The page table of the material cache: a window of TERRAIN_WINDOW by TERRAIN_WINDOW pages of
// each level around the camera, level k in the rows from k * TERRAIN_WINDOW. An entry holds the
// page of the finest resident level at or above its own in its low 16 bits, that level from
// bit 16 and TERRAIN_PAGE_VALID, 0 where no level is resident. The rows after the windows hold
// the seconds each page of the pool was born at, which it fades in from (terrain_cache_fade).
@group(1) @binding(21) var terrain_table: texture_2d<u32>;

// The gust bands of the wind of the far field of a Grass over one period of the gust field,
// TERRAIN_WIND_TEXELS texels per unit of it (wind_band of wind_gust.wgsl).
@group(1) @binding(22) var terrain_wind: texture_2d<f32>;


// Texels along the edge of a page of the material cache, without its border
const TERRAIN_PAGE: f32 = 128.0;

// Pages along the edge of the window of a level of the material cache
const TERRAIN_WINDOW: i32 = 128;

// Bit of an entry of the page table with a resident page
const TERRAIN_PAGE_VALID: u32 = 0x80000000u;

// Bit of an entry of the page table whose page fades in (terrain_cache_fade)
const TERRAIN_PAGE_FADING: u32 = 0x01000000u;

// Texels of the gust bands per unit of the gust field, and the units of their period
const TERRAIN_WIND_TEXELS: f32 = 16.0;
const TERRAIN_WIND_PERIOD: f32 = 32.0;

// What a vertex of a tile passes on. uv.xy the UVs of the material, the TextureTransform of the
// mesh UVs or the offset of a projected mapping (mapping_offset), uv.zw the grid uv of the
// morphed vertex, where the fragments read the masks and the bake. object what a projected
// mapping projects (mapping_world). color the color of the material and its alpha; tile the
// slot of the tile, the focus relative to its center and the morph distances in tile sizes
// (pack2x16float); material its metallic and roughness, 1 plus its mapping blend (0 without a
// mapping) and its emission (pack2x16float); extra the planet light slot in its second byte and
// the dither code of the DrawRange in its high half. ground the place of the vertex in meters in
// the frame of a terrain with a biome, as the surface of the tile places the tile in it.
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
        pack2x16float(t.morph.zw / size), u32(ground.w));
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

// Up component of the normal below which a terrain fragment takes none of the light of its
// field, which the bake spreads top down over a steep face, and above which it takes all of it.
const TERRAIN_BAKE_STEEP: f32 = 0.35;
const TERRAIN_BAKE_FLAT: f32 = 0.6;

// Where a fragment of a terrain tile reads its field: the uv of its texel in the cell of its
// tile, in the cell of the next coarser level, and the fade between them as the vertex stage
// morphs the grid.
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

// Whether the fragments of the batch have a field atlas.
fn terrain_baking() -> bool {
    return (blending.flags & (BLEND_TERRAIN | BLEND_MASKED)) == (BLEND_TERRAIN | BLEND_MASKED) &&
        blending.bake != 0u;
}

// What a fragment of a terrain tile reads from its field (terrain_bake): x the light of the sun
// the heights let through, y their ambient occlusion, z the share the TextureLayers cover and w
// 1 where the field exists; (1, 1, 0, 0) without one.
fn terrain_field_light(at: TerrainBakeAt) -> vec4f {
    if (!terrain_baking()) {
        return vec4f(1.0, 1.0, 0.0, 0.0);
    }
    var v = textureSampleLevel(terrain_bake, material_sampler, at.fine, 0u, 0.0);
    if (at.morph > 0.0) {
        let c = textureSampleLevel(terrain_bake, material_sampler, at.coarse, 0u, 0.0);
        v = select(mix(v, c, at.morph), vec4f(0.0), c.a == 0.0);
    }
    return select(vec4f(v.rgb, 1.0), vec4f(1.0, 1.0, 0.0, 0.0), v.a == 0.0);
}

// A layer of the field of the tile of a fragment, faded into that of the next coarser level as
// the vertex stage morphs the grid.
fn terrain_field(at: TerrainBakeAt, layer: u32) -> vec4f {
    var v = textureSampleLevel(terrain_bake, material_sampler, at.fine, layer, 0.0);
    if (at.morph > 0.0) {
        v = mix(v, textureSampleLevel(terrain_bake, material_sampler, at.coarse, layer, 0.0),
            at.morph);
    }
    return v;
}

// The layers of a fragment of a terrain with a biome from its material cache, valid where a level
// of the cache holds its place, and the height its TextureLayers settle in below.
struct TerrainBaked {
    layers: Layers,
    low: f32,
    valid: bool,
};

// Edge of a texel of a level of the material cache in meters.
fn terrain_cache_texel(level: u32) -> f32 {
    return blending.cache.params.x * exp2(f32(level));
}

// The first page of the window of a level of the material cache.
fn terrain_cache_origin(level: u32) -> vec2i {
    let o = blending.cache.origins[level >> 1u];
    return select(o.xy, o.zw, (level & 1u) != 0u);
}

// The entry of the page table of the finest level at or above a level whose window holds the
// place g in meters in the frame of the terrain, the page of the coarsest level nearest to it
// where none does, 0 where that is not resident either.
fn terrain_cache_entry(g: vec2f, level: u32) -> u32 {
    let levels = u32(blending.cache.params.w);
    for (var l = level; l < levels; l++) {
        let span = TERRAIN_PAGE * terrain_cache_texel(l);
        var s = vec2i(floor(g / span)) - terrain_cache_origin(l);
        if (l + 1u == levels) {
            s = clamp(s, vec2i(0), vec2i(TERRAIN_WINDOW - 1));
        }
        if (all(s >= vec2i(0)) && all(s < vec2i(TERRAIN_WINDOW))) {
            return textureLoad(terrain_table, vec2i(s.x, i32(l) * TERRAIN_WINDOW + s.y), 0).x;
        }
    }
    return 0u;
}

// Seconds over which a page baked while the terrain shows fades in over the next coarser level
// (TERRAIN_FADE of gpu_terrain_cache.c).
const TERRAIN_FADE: f32 = 0.25;

// How far a page of the pool has faded in, from the seconds it was born at.
fn terrain_cache_fade(page: u32) -> f32 {
    let levels = i32(blending.cache.params.w);
    let at = vec2i(i32(page % u32(TERRAIN_WINDOW)), levels * TERRAIN_WINDOW +
        i32(page / u32(TERRAIN_WINDOW)));
    let born = bitcast<f32>(textureLoad(terrain_table, at, 0).x);
    return saturate((blending.cache.wind.w - born) / TERRAIN_FADE);
}

// The level of the material cache of a footprint with axes of lx and ly meters: that of the
// larger of its shorter axis and its longer axis over the anisotropy, with the bias.
fn terrain_cache_lambda(lx: f32, ly: f32) -> f32 {
    let p = blending.cache.params;
    let footprint = max(min(lx, ly), max(lx, ly) / max(p.z, 1.0));
    return clamp(log2(max(footprint, 1e-12) / p.x) + p.y, 0.0, max(p.w - 1.0, 0.0));
}

// The maps of the material cache at the place g of a fragment for a level, with the derivatives
// of g across the fragment, from the page of the finest resident level at or above it with the
// anisotropic filter of the material sampler, its footprint shrunk to stay within the border of
// the page, that level and how far its page faded in; above the levels where none holds the place.
struct TerrainCacheTexel {
    albedo: vec3f,
    normal: vec2f,
    ormh: vec4f,
    level: u32,
    fade: f32,
};

fn terrain_cache_read(g: vec2f, jx: vec2f, jy: vec2f, level: u32) -> TerrainCacheTexel {
    var o: TerrainCacheTexel;
    let entry = terrain_cache_entry(g, level);
    o.level = 0xFFFFu;
    if ((entry & TERRAIN_PAGE_VALID) == 0u) {
        return o;
    }
    let r = (entry >> 16u) & 0xFFu;
    let texel = terrain_cache_texel(r);
    let span = TERRAIN_PAGE * texel;
    let origin = vec2f(terrain_cache_origin(r)) * span;
    let rel = (g - origin) / texel;
    let local = clamp(rel - floor(rel / TERRAIN_PAGE) * TERRAIN_PAGE, vec2f(0.0),
        vec2f(TERRAIN_PAGE));
    let page = entry & 0xFFFFu;
    let border = f32(blending.cache.pool.x);
    let across = blending.cache.pool.y;
    let corner = vec2f(f32(page % across), f32(page / across)) * (TERRAIN_PAGE + 2.0 * border) +
        vec2f(border);
    let dims = vec2f(textureDimensions(terrain_pages));
    let uv = (corner + local) / dims;
    let half = 0.5 * (abs(jx) + abs(jy)) / texel;
    let room = vec2f(border - 0.5) + min(local, vec2f(TERRAIN_PAGE) - local);
    let fit = min(1.0, min(room.x / max(half.x, 1e-6), room.y / max(half.y, 1e-6)));
    let gx = jx * fit / (texel * dims);
    let gy = jy * fit / (texel * dims);
    o.albedo = textureSampleGrad(terrain_pages, material_sampler, uv, gx, gy).rgb;
    let n = textureSampleGrad(terrain_page_normal, material_sampler, uv, gx, gy);
    o.normal = select(n.rg, n.ra, blending.cache.pool.w != 0u);
    o.ormh = textureSampleGrad(terrain_page_ormh, material_sampler, uv, gx, gy);
    o.level = r;
    o.fade = select(1.0, terrain_cache_fade(page), (entry & TERRAIN_PAGE_FADING) != 0u);
    return o;
}

fn terrain_cache_mix(a: TerrainCacheTexel, b: TerrainCacheTexel, w: f32) -> TerrainCacheTexel {
    var o = a;
    o.albedo = mix(a.albedo, b.albedo, w);
    o.normal = mix(a.normal, b.normal, w);
    o.ormh = mix(a.ormh, b.ormh, w);
    return o;
}

// The layers of a fragment of a terrain with a biome from its material cache: at the level of
// its footprint in the frame of the terrain, the larger of its shorter axis and its longer axis
// over the anisotropy, faded into the next coarser level as a mip level fades into the next and
// as far as its page has not faded in yet, from the finest resident levels at or above them. The
// normal of the cache, in the tangent frame of the terrain, is turned onto the normal of the
// fragment.
@diagnostic(off, derivative_uniformity)
fn terrain_cache_layers(f: TerrainOut, geometric: vec3f) -> TerrainBaked {
    let g = f.ground;
    let jx = dpdx(g);
    let jy = dpdy(g);
    var m: TerrainBaked;
    m.valid = false;
    if (blending.cache.pool.z == 0u) {
        return m;
    }
    let mat = blending.materials[0];
    if (blending.cache.pool.z == 2u ||
        (f.tile.w == 1u && mat.flags == 0u && mat.variation == 0u)) {
        let color = textureSampleGrad(blend_albedo, material_sampler, g * mat.scale, 0u,
            jx * mat.scale, jy * mat.scale);
        m.layers.albedo = vec4f(color.rgb, 1.0);
        m.layers.emissive = vec3f(1.0);
        m.layers.orm = vec3f(1.0);
        m.layers.normal = geometric;
        m.low = 0.5;
        m.valid = true;
        return m;
    }
    let lambda = terrain_cache_lambda(length(jx), length(jy));
    let level = u32(lambda);
    var t = terrain_cache_read(g, jx, jy, level);
    if (t.level == 0xFFFFu) {
        return m;
    }
    let w = select(1.0, 1.0 - (lambda - f32(level)), t.level == level) * t.fade;
    if (w < 1.0) {
        let c = terrain_cache_read(g, jx, jy, t.level + 1u);
        if (c.level != 0xFFFFu) {
            t = terrain_cache_mix(c, t, w);
        }
    }
    let xy = t.normal * 2.0 - 1.0;
    let tangent = tangent_along(vec3f(1.0, 0.0, 0.0), geometric);
    let bitangent = tangent_along(vec3f(0.0, 0.0, -1.0), geometric);
    let z = sqrt(max(1.0 - dot(xy, xy), 0.0));
    m.layers.albedo = vec4f(t.albedo * 2.0, 1.0);
    m.layers.emissive = vec3f(1.0);
    m.layers.orm = vec3f(t.ormh.r, t.ormh.g * 2.0, t.ormh.b);
    m.layers.normal = normalize(tangent * xy.x + bitangent * xy.y + geometric * z);
    m.layers.frame = Frame(tangent, bitangent, false);
    m.low = t.ormh.a;
    m.valid = true;
    return m;
}

// The two materials of a fragment that weigh the most, and their weights, normalized; b has a
// weight of 0 where one material is alone. They are the ones the palette hex tiles.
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

// Meters over which the world strata repeat, so their noise stays exact far from the origin.
const STRATA_SPAN: i32 = 30720;

// How the strata of a triplanar material move its side projections up and down, in meters, and
// what its albedo is multiplied by for the formation of the bed.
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

// The strata of a fragment of a material whose strata (BlendMaterial.strata) fold by fold meters
// and tint by tint: beds 30 m apart in the absolute world height, lifted by broad and fine folds
// over the world and thickening and thinning over the height, each a formation of its own
// brightness and hue.
fn terrain_strata(f: TerrainOut, strata: u32) -> TerrainStrata {
    var s: TerrainStrata;
    s.lift = 0.0;
    s.tint = vec3f(1.0);
    let v = unpack2x16float(strata);
    let fold = v.x;
    let tint = v.y;
    if (fold <= 0.0 && tint <= 0.0) {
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
    s.lift = lift;
    s.tint = max(vec3f(1.0) + tint * (band * vec3f(1.0, 0.94, 0.86) +
        hue * vec3f(0.35, 0.05, -0.3)), vec3f(0.0));
    return s;
}

// The layers of a fragment of the palette and how low it lies in their heights.
struct TerrainLayers {
    layers: Layers,
    low: f32,
};

// Hash of a lattice point of the macro variation.
fn terrain_macro_hash(c: vec2i) -> u32 {
    var h = (bitcast<u32>(c.x) * 0x8da6b343u) ^ (bitcast<u32>(c.y) * 0xd8163841u);
    h = (h ^ (h >> 15u)) * 0x2c1b3c6du;
    h = (h ^ (h >> 12u)) * 0x297a2d39u;
    return h ^ (h >> 15u);
}

// Value noise of the macro variation at p, -1..1, smooth across the lattice of a seed.
fn terrain_macro_noise(p: vec2f, seed: u32) -> f32 {
    let i = vec2i(floor(p));
    let f = p - floor(p);
    let u = f * f * (3.0 - 2.0 * f);
    let k = seed * 0x9e3779b9u;
    let a = f32(hash_lowbias32(terrain_macro_hash(i) ^ k) >> 8u);
    let b = f32(hash_lowbias32(terrain_macro_hash(i + vec2i(1, 0)) ^ k) >> 8u);
    let c = f32(hash_lowbias32(terrain_macro_hash(i + vec2i(0, 1)) ^ k) >> 8u);
    let d = f32(hash_lowbias32(terrain_macro_hash(i + vec2i(1, 1)) ^ k) >> 8u);
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y) / 8388608.0 - 1.0;
}

// How the brightness of red, green and blue follows the brightness of the macro variation, and
// its hue, and how far the roughness follows the brightness.
const TERRAIN_MACRO_BRIGHT: vec3f = vec3f(0.85, 0.8, 0.7);
const TERRAIN_MACRO_HUE: vec3f = vec3f(0.3, 0.08, -0.35);
const TERRAIN_MACRO_ROUGH: f32 = 0.3;

// How the macro variation of amount over patches per meter changes the brightness, hue and
// roughness of the materials at the place g in meters: the factor of the albedo and of the
// roughness. Brighter patches are drier, warmer and rougher.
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
    let n = textureSampleGrad(blend_normal, material_sampler, at, s, gx, gy);
    let xy = select(n.xy, n.xw, (blending.flags & BLEND_NORMAL_LA) != 0u) * 2.0 - 1.0;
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
fn terrain_palette_layers(f: TerrainOut, geometric: vec3f, slope: vec2f) -> TerrainLayers {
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
    let dx3 = vec3f(px.x, dot(slope, px), px.y);
    let dy3 = vec3f(py.x, dot(slope, py), py.y);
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
        let triplanar = (m.flags & MATERIAL_TRIPLANAR) != 0u;
        var strata: TerrainStrata;
        strata.lift = 0.0;
        strata.tint = vec3f(1.0);
        if (triplanar && m.strata != 0u) {
            strata = terrain_strata(f, m.strata);
        }
        if (triplanar && sides.y < 1.0) {
            let lifted = p3 + vec3f(0.0, strata.lift, 0.0);
            t.albedo *= sides.y;
            t.ormh *= sides.y;
            t.normal *= sides.y;
            if (sides.x > 0.0) {
                let a = terrain_palette_side(s, lifted, dx3, dy3,
                    vec3f(0.0, 0.0, -sign(geometric.x)), geometric);
                t.albedo += sides.x * a.albedo;
                t.ormh += sides.x * a.ormh;
                t.normal += sides.x * a.normal;
            }
            if (sides.z > 0.0) {
                let a = terrain_palette_side(s, lifted, dx3, dy3,
                    vec3f(sign(geometric.z), 0.0, 0.0), geometric);
                t.albedo += sides.z * a.albedo;
                t.ormh += sides.z * a.ormh;
                t.normal += sides.z * a.normal;
            }
        }
        t.albedo *= strata.tint;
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

// The layers of a fragment of a terrain without a biome: its PbrTextures with a triplanar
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

// The surface of a fragment lit by the sun and the ambient occlusion its heights let through
// (terrain_field_light), less so on steep faces (TERRAIN_BAKE_STEEP).
fn terrain_lit_heights(near: Surface, light: vec4f, geometric: vec3f) -> Surface {
    var s = near;
    if (light.w == 0.0) {
        return s;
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

// The gust band of the wind of a Grass at a place of the gust field (wind_band), from the gust
// bands of the terrain when they were made for its direction, bilinear between their texels
// over the period of the field, else evaluated.
fn terrain_wind_band(u: vec2f, dir: vec2f) -> f32 {
    let w = blending.cache.wind;
    if (w.z == 0.0 || any(abs(w.xy - dir) > vec2f(1e-4))) {
        return wind_band(u, dir);
    }
    let size = i32(TERRAIN_WIND_PERIOD * TERRAIN_WIND_TEXELS);
    let t = u * TERRAIN_WIND_TEXELS - vec2f(0.5);
    let f = floor(t);
    let a = t - f;
    let c = vec2i(f);
    let c0 = ((c % size) + size) % size;
    let c1 = (((c + 1) % size) + size) % size;
    let v00 = textureLoad(terrain_wind, c0, 0).r;
    let v10 = textureLoad(terrain_wind, vec2i(c1.x, c0.y), 0).r;
    let v01 = textureLoad(terrain_wind, vec2i(c0.x, c1.y), 0).r;
    let v11 = textureLoad(terrain_wind, c1, 0).r;
    return mix(mix(v00, v10, a.x), mix(v01, v11, a.x), a.y);
}

// Brightness of the canopy of a grass far field at a local world x and z in the wave of the
// wind (grass_wind_wave, its gust from the gust bands of the terrain), the wave the blades bend
// with: brighter where a gust bends the blades further than the mean lean of the wind, more so
// where they lean away from the eye, darker in the lull behind it. 1 in a calm.
fn terrain_grass_wind(g: BlendGrass, xz: vec2f, v: vec3f) -> f32 {
    let w = GrassWind(g.wind_field, g.wind_strength, g.wind_time);
    let speed = w.strength.x;
    if (speed <= 0.0) {
        return 1.0;
    }
    let dir = w.field.xy;
    let gust = w.strength.y;
    let band = terrain_wind_band((xz - w.field.zw) * w.strength.z, dir);
    let gf = 1.0 + gust * (2.0 * band - 1.0);
    let s = speed * max(1.0 + GRASS_WIND_GUST_GAIN * (gf - 1.0), 0.0) / GRASS_WIND_FULL;
    let phase = GRASS_WIND_TAU * w.strength.w - 0.5 * dot(xz, dir) * w.strength.z;
    let along = 1.0 + GRASS_WIND_SWAY * sin(phase);
    let cross = GRASS_WIND_CROSS * sin(2.0 * phase + 1.3);
    let wave = dir * (s * along) + vec2f(-dir.y, dir.x) * (s * cross);
    let strength = length(wave);
    let lean = grass_wind_lean(strength) - grass_wind_lean(speed / GRASS_WIND_FULL);
    let along_dir = select(vec2f(0.0), wave / max(strength, 1e-6), strength > 1e-6);
    let flat = -v.xz;
    let away = dot(along_dir, flat * inverseSqrt(max(dot(flat, flat), 1e-12)));
    return max(1.0 + TERRAIN_GRASS_SHEEN * lean * mix(0.6, 1.0, away * 0.5 + 0.5),
        TERRAIN_GRASS_SHEEN_MIN);
}

// The variation of a Grass of an amount from the dry, lush and tall patches of the field of a
// fragment, as grass_field_variation gives it.
fn terrain_grass_variation(patches: vec3f, amount: f32) -> vec4f {
    let d = patches.x;
    let tint = mix(vec3f(1.0), GRASS_FIELD_DRY_TINT, d) *
        mix(vec3f(1.0), GRASS_FIELD_LUSH_TINT, patches.y);
    let height = mix(GRASS_FIELD_SHORT, 1.0, patches.z) * mix(1.0, 0.85, d);
    let a = saturate(amount);
    return vec4f(mix(vec3f(1.0), tint, a), mix(1.0, height, a));
}

// The surface of a fragment of a terrain tile under the far field of one Grass on the terrain
// (BlendUniforms.grass): it fades in over the distances where the blades thin out and shrink
// away, by the distance to the eye as the blades fade, so the edge of the blades never shows as a
// ring. Where its blades grow at the full density of their Grass, the canopy covers the share of
// the ground they cover from above, more of it at grazing angles, where the eye sees more blade
// and less soil, and less where the height of the variation is lower; elsewhere it covers that
// in proportion to the share of the density the materials give the Grass (BlendMaterial.grass),
// everywhere in full for a Grass without materials, so the ground between sparse blades keeps
// the colors and variation of its materials as it shows between the blades. It takes the colors
// of the blades with the variation over the world (the field of the tile), a filtered normal, a
// rough specular that roughens with distance, the occlusion between the blades and the
// brightness of the waves of the wind.
fn terrain_grass_one(s: Surface, g: BlendGrass, share: f32, patches: vec3f, f: TerrainOut,
    v: vec3f, d: f32, pixel: f32, geometric: vec3f, covered: f32) -> Surface
{
    var out = s;
    let density = select(1.0, saturate(share), g.config.z != 0u);
    let span = g.range;
    let field = grass_field_fade(span.w, f32(g.config.w), pixel);
    let fade = max(smoothstep(span.x, max(span.y, span.x + 1e-3), d), field);
    if (fade <= 0.0 || density <= 0.0) {
        return out;
    }

    let variation = terrain_grass_variation(patches, g.base.w);
    let ndv = max(dot(geometric, v), TERRAIN_GRASS_GRAZING);
    let gaps = 1.0 - g.tip.w;
    let cover = 1.0 - pow(gaps, variation.w / ndv);
    let k = fade * density * cover * (1.0 - saturate(covered));
    let grazing = 1.0 - ndv;
    let tips = mix(TERRAIN_GRASS_TIPS_TOP, TERRAIN_GRASS_TIPS_GRAZING, grazing);
    var grain = 1.0;
    if (field > 0.0) {
        let p = f.ground / max(span.w, 1e-4);
        let q = vec2f(p.x - 0.5 * p.y, p.y + 0.5 * p.x);
        let lean = sin(q.y * 2.1 + sin(q.x * 1.7));
        let tuft = grass_field_noise(vec2f(q.x + lean * 0.32, q.y) * vec2f(6.0, 1.8), 6u);
        let detail = 1.0 - smoothstep(0.12, 0.32, pixel / max(span.w, 1e-4));
        grain += (tuft - 0.5) * 0.96 * field * detail;
    }
    let color = mix(g.base.rgb, g.tip.rgb, tips) * variation.rgb * grain *
        terrain_grass_wind(g, f.world.xz, v);
    let upright = normalize(mix(geometric, vec3f(0.0, 1.0, 0.0), TERRAIN_GRASS_UPRIGHT));
    let facing = normalize(mix(upright, v, TERRAIN_GRASS_FACING * grazing * grazing));
    let rough = mix(TERRAIN_GRASS_ROUGH_NEAR, TERRAIN_GRASS_ROUGH_FAR,
        saturate(d / max(span.z * TERRAIN_GRASS_ROUGH_REACH, 1e-3)));
    out.albedo = mix(out.albedo, color, k);
    out.metallic = mix(out.metallic, 0.0, k);
    out.roughness = mix(out.roughness, rough, k);
    let occlusion = mix(TERRAIN_GRASS_OCCLUSION.x, TERRAIN_GRASS_OCCLUSION.y, grazing);
    let sun = mix(TERRAIN_GRASS_SUN.x, TERRAIN_GRASS_SUN.y, grazing);
    out.occlusion *= mix(1.0, occlusion, k);
    out.shade = 1.0 - (1.0 - out.shade) * mix(1.0, sun, k);
    out.emissive *= 1.0 - k;
    out.normal = normalize(mix(out.normal, facing, k));
    return out;
}

// A Grass on the terrain (BlendUniforms.grass), read at a constant index: Metal's compiler slows
// the whole fragment shader down where it indexes the array with a variable, even where that
// code never runs.
fn terrain_grass_at(i: u32) -> BlendGrass {
    switch i {
        case 0u: {
            return blending.grass[0];
        }
        case 1u: {
            return blending.grass[1];
        }
        case 2u: {
            return blending.grass[2];
        }
        default: {
            return blending.grass[3];
        }
    }
}

// The distance from the eye the nearest far field of the Grasses on the terrain starts to fade in
// at, the first Grass being on, read at constant indices (terrain_grass_at).
fn terrain_grass_reach(pixel: f32) -> f32 {
    let g = blending.grass[0];
    if (blending.grass[1].config.y != 0u || g.range.w < 1.8 * pixel * f32(g.config.w)) {
        return -1.0;
    }
    return g.range.x;
}

// The surface of a fragment of a terrain tile under the far fields of the Grasses on the terrain,
// each over what the ones before it left (terrain_grass_one) up to the first Grass that is off,
// with the shares of their density and the patches of their variation from the field of the
// tile, read where a far field reaches. The Grasses are read at constant indices
// (terrain_grass_at).
fn terrain_grass(f: TerrainOut, at: TerrainBakeAt, near: Surface, geometric: vec3f,
    covered: f32) -> Surface {
    var s = near;
    if (blending.grass[0].config.y == 0u || view.lights.z > 1u) {
        return s;
    }
    let to_eye = view.camera.xyz - f.world;
    let d = length(to_eye);
    let pixel = 2.0 * view.cluster.y * view.viewport.w * select(d, 1.0, view.lights.w != 0u);
    if (d <= terrain_grass_reach(pixel)) {
        return s;
    }
    let v = to_eye / max(d, 1e-6);
    var shares = vec4f(1.0);
    var patches = vec3f(0.0, 0.0, 1.0);
    if (terrain_baking()) {
        shares = terrain_field(at, 1u);
        patches = terrain_field(at, 2u).xyz;
    }
    for (var i = 0u; i < 4u; i++) {
        let g = terrain_grass_at(i);
        if (g.config.y == 0u) {
            break;
        }
        let share = select(select(shares.w, shares.z, i == 2u), select(shares.y, shares.x,
            i == 0u), i < 2u);
        s = terrain_grass_one(s, g, share, patches, f, v, d, pixel, geometric, covered);
    }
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
    s.occlusion = min(s.occlusion, view_occlusion(f.pos, f.world));
    let v = normalize(view.camera.xyz - f.world);
    let reflected = shade(s, v, f.world);
    var color = reflected.diffuse + reflected.specular;
    color = fogged(color, 1.0, f.pos, f.world);

    return vec4f(color, 1.0);
}

// A tile of a terrain with a biome shades the layers of its palette from its material cache
// (terrain_cache_layers), with its TextureLayers, lit by the sun and the ambient occlusion of
// its heights and under the far fields of the Grasses on the terrain, both from the field of its
// tile. Where no level of the cache holds the fragment yet it shades the color of its material.
@fragment fn fs_terrain(f: TerrainOut) -> @location(0) vec4f {
#ifdef BOX_COOKIES
    cookie_fragment(f.world);
#endif
    let geometric = normalize(f.normal);
    var c = terrain_cache_layers(f, geometric);
    if (!c.valid) {
        c.layers.albedo = vec4f(1.0);
        c.layers.emissive = vec3f(1.0);
        c.layers.orm = vec3f(1.0);
        c.layers.normal = geometric;
        c.low = 0.5;
    }
    var s = surface_of(f, geometric, c.layers);
    var covered = 0.0;
#ifdef BOX_TEXTURE_LAYERS
    if (layers_reach(f.world.y, layers_ground(f.world))) {
        s = layered(f, s, blend_heights, 0u, c.low);
        covered = layers_covered;
    }
#endif
    let at = terrain_bake_at(f);
    s = terrain_lit_heights(s, terrain_field_light(at), geometric);
    return terrain_lit(f, terrain_grass(f, at, s, geometric, covered));
}

@fragment fn fs_terrain_plain(f: TerrainOut) -> @location(0) vec4f {
#ifdef BOX_COOKIES
    cookie_fragment(f.world);
#endif
    let geometric = normalize(f.normal);
    var s = surface_of(f, geometric, terrain_plain_layers(f, geometric));
#ifdef BOX_TEXTURE_LAYERS
    s = layered(f, s, layer_maps, 0u, 0.0);
#endif
    return terrain_lit(f, s);
}

// What a bake writes into the layers of the field atlas of a terrain grid mesh.
struct TerrainBakeOut {
    @location(0) light: vec4f,
    @location(1) shares: vec4f,
    @location(2) patches: vec4f,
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

// The shares of the density of the far fields of the Grasses on the materials of a control
// (BlendMaterial.grass), Grass k in component k.
fn terrain_control_grass(c: PaletteControl) -> vec4f {
    var share = vec4f(0.0);
    for (var k = 0u; k < 4u; k++) {
        share += c.w[k] * unpack4x8unorm(blending.materials[min(c.ids[k], 63u)].grass);
    }
    return share;
}

// The fragment stage of a bake: the light of the sun and the ambient occlusion the heights of
// the terrain let through at the texel, on the Catmull-Rom heights of the tile, the shares of the
// density of the far fields of the Grasses from the control of the texel and the dry, lush and
// tall patches of the grass variation over the world (grass_field_variation).
@fragment fn fs_terrain_bake(f: TerrainOut) -> TerrainBakeOut {
    let bake = terrain_bake_params;
    let texels = bake.cell.z;
    let rough = bake.cell.w > 0.5;
    let uv = clamp((f.pos.xy - bake.cell.xy - vec2f(0.5)) / (texels - 1.0), vec2f(0.0),
        vec2f(1.0));
    let g = uv * terrain_bake_steps();
    let h = terrain_smooth(g, rough);
    let p = bake.tile.xy + uv * bake.tile.z;
    let texel = terrain_bake_meters() / (texels - 1.0);
    let o = render_origin(view.origin);
    let xz = f.world.xz + vec2f(o.whole.xz) + o.rest.xz;
    let dry = grass_field_noise(xz / GRASS_FIELD_DRY, 1u) * 0.7 +
        grass_field_noise(xz / GRASS_FIELD_DRY_DETAIL, 2u) * 0.3;
    let lush = grass_field_noise(xz / GRASS_FIELD_LUSH, 3u);
    let tall = grass_field_noise(xz / GRASS_FIELD_TALL, 4u) * 0.7 +
        grass_field_noise(xz / GRASS_FIELD_TALL_DETAIL, 5u) * 0.3;
    let d = smoothstep(0.45, 0.8, dry);
    var out: TerrainBakeOut;
    out.light = vec4f(terrain_bake_sun(p, h, texel), terrain_bake_ao(p, h, texel), 0.0, 1.0);
    out.shares = terrain_control_grass(terrain_control(f));
    out.patches = vec4f(d, smoothstep(0.45, 0.85, lush) * (1.0 - d), smoothstep(0.2, 0.75, tall),
        1.0);
    return out;
}

// A fragment of a page of the material cache in the scratch image (box_gpu_terrain_page_params_t
// in terrain_bake_params): cell the pixel of the first texel of the page; tile x and z of the
// first texel of the page without its border in meters, the edge of a texel and the border; info
// the terrain index and the instance slot of a tile of the terrain whose frame the page takes.
struct TerrainPageOut {
    @builtin(position) pos: vec4f,
    @location(0) @interpolate(flat) ground: vec4f,
    @location(1) @interpolate(flat) m0: vec4f,
    @location(2) @interpolate(flat) m1: vec4f,
    @location(3) @interpolate(flat) m2: vec4f,
    @location(4) @interpolate(flat) m3: vec4f,
};

fn terrain_fill(i: u32) -> vec4f {
    let c = vec2f(f32((i << 1u) & 2u), f32(i & 2u));
    return vec4f(c * 2.0 - 1.0, 0.5, 1.0);
}

@vertex fn vs_terrain_page(@builtin(vertex_index) i: u32) -> TerrainPageOut {
    let rep = terrain_bake_params.info.y;
    let model = instance_model(transforms[rep], view.origin);
    return TerrainPageOut(terrain_fill(i), surfaces[rep].p[6], model[0], model[1], model[2],
        model[3]);
}

@vertex fn vs_terrain_fill(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
    return terrain_fill(i);
}

// What a page bake writes into the scratch images, as the pages hold it.
struct TerrainPageBakeOut {
    @location(0) albedo: vec4f,
    @location(1) normal: vec4f,
    @location(2) ormh: vec4f,
};

// The layers of the palette at a texel of a page (terrain_palette_layers) as the tile that draws
// at its place gives them (terrain_index_find), on the Catmull-Rom heights of that tile with its
// control morphed as it draws, the normal in the tangent frame of the terrain. A texel no tile
// draws at takes plain layers.
@fragment fn fs_terrain_page(v: TerrainPageOut) -> TerrainPageBakeOut {
    let bake = terrain_bake_params;
    let texel = bake.tile.z;
    let local = v.pos.xy - bake.cell.xy - vec2f(bake.tile.w);
    var f: TerrainOut;
    f.pos = v.pos;
    f.ground = bake.tile.xy + local * texel;
    let size0 = terrain_index_size();
    let found = terrain_index_find(f.ground / size0);
    let steps = terrain_bake_steps();
    var hg = vec3f(0.0);
    var size = v.ground.z;
    var uv = vec2f(0.5);
    if (found.slot != 0u) {
        size = size0 * exp2(f32(found.level));
        uv = found.uv;
        hg = terrain_smooth_grad(found.slot - 1u, uv * steps);
    }
    let step = size / steps;
    let geometric = normalize(vec3f(-hg.y / step, 1.0, -hg.z / step));
    let model = mat4x4f(v.m0, v.m1, v.m2, v.m3);
    let unit = (f.ground - v.ground.xy) / max(v.ground.z, 1e-6);
    let world = model * vec4f(unit.x, hg.x, unit.y, 1.0);
    let o = render_origin(view.origin);
    f.world = world.xyz;
    f.height = world.y + f32(o.whole.y) + o.rest.y;
    f.normal = geometric;
    f.uv = vec4f(uv, uv);
    f.object = vec4f(0.0, 0.0, 0.0, 1.0);
    f.color = vec4f(1.0);
    f.tile = vec4u(max(found.slot, 1u) - 1u, pack2x16float(found.morph.xy),
        pack2x16float(found.morph.zw), 0u);
    f.material = vec4u(0u);
    f.extra = 0u;
    let slope = model[1].y * hg.yz / step +
        vec2f(model[0].y, model[2].y) / max(v.ground.z, 1e-6);
    var b = terrain_palette_layers(f, geometric, slope);
    if (found.slot == 0u) {
        b.layers.albedo = vec4f(1.0);
        b.layers.orm = vec3f(1.0);
        b.layers.normal = geometric;
        b.low = 0.5;
    }
    let tangent = tangent_along(vec3f(1.0, 0.0, 0.0), geometric);
    let bitangent = tangent_along(vec3f(0.0, 0.0, -1.0), geometric);
    let n = b.layers.normal;
    let orm = b.layers.orm;
    var out: TerrainPageBakeOut;
    out.albedo = vec4f(b.layers.albedo.rgb * 0.5, 1.0);
    out.normal = vec4f(vec2f(dot(n, tangent), dot(n, bitangent)) * 0.5 + 0.5, 0.0, 1.0);
    out.ormh = vec4f(orm.r, orm.g * 0.5, orm.b, clamp(b.low, 0.0, 1.0));
    return out;
}

// The pages of the material cache the fragments of a view want, a bit per page of the window of
// each level, level k from bit k * TERRAIN_WINDOW * TERRAIN_WINDOW, and the depth of the view
// the fragments of the terrain are tested against. The fragments draw at a pixel of every
// TERRAIN_FEEDBACK_SCALE by TERRAIN_FEEDBACK_SCALE pixels of the view.
@group(3) @binding(33) var<storage, read_write> terrain_feedback: array<atomic<u32>>;
@group(3) @binding(34) var terrain_feedback_depth: texture_depth_2d;

const TERRAIN_FEEDBACK_SCALE: f32 = 4.0;
const TERRAIN_FEEDBACK_TOLERANCE: f32 = 0.02;

// Want the page of a level of the material cache at the place g.
fn terrain_feedback_want(g: vec2f, level: u32) {
    let s = vec2i(floor(g / (TERRAIN_PAGE * terrain_cache_texel(level)))) -
        terrain_cache_origin(level);
    if (any(s < vec2i(0)) || any(s >= vec2i(TERRAIN_WINDOW))) {
        return;
    }
    let bit = (level * u32(TERRAIN_WINDOW) + u32(s.y)) * u32(TERRAIN_WINDOW) + u32(s.x);
    let mask = 1u << (bit & 31u);
    if ((atomicLoad(&terrain_feedback[bit >> 5u]) & mask) == 0u) {
        atomicOr(&terrain_feedback[bit >> 5u], mask);
    }
}

// A fragment of the terrain that the view shows wants the pages of the level of its footprint
// and the next coarser level, which it reads.
@diagnostic(off, derivative_uniformity)
@fragment fn fs_terrain_feedback(f: TerrainOut) -> @location(0) vec4f {
    let g = f.ground;
    let lx = length(dpdx(g)) / TERRAIN_FEEDBACK_SCALE;
    let ly = length(dpdy(g)) / TERRAIN_FEEDBACK_SCALE;
    let dims = vec2i(textureDimensions(terrain_feedback_depth));
    let at = min(vec2i(f.pos.xy * TERRAIN_FEEDBACK_SCALE), dims - vec2i(1));
    let depth = textureLoad(terrain_feedback_depth, at, 0);
    if (blending.cache.pool.z != 0u && f.pos.z >= depth * (1.0 - TERRAIN_FEEDBACK_TOLERANCE)) {
        let levels = u32(blending.cache.params.w);
        let level = min(u32(terrain_cache_lambda(lx, ly)), levels - 1u);
        terrain_feedback_want(g, level);
        terrain_feedback_want(g, min(level + 1u, levels - 1u));
    }
    return vec4f(0.0);
}

// A texel of the gust bands of the wind in the direction terrain_bake_params.sun.xz.
@fragment fn fs_terrain_wind(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    let u = pos.xy / TERRAIN_WIND_TEXELS;
    return vec4f(wind_band(u, terrain_bake_params.sun.xz), 0.0, 0.0, 1.0);
}
