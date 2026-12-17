// Grass cache passes (gpu_grass_cache.c): each view keeps the blades of a Grass around its camera
// in a cache of patches, made once when a patch comes into range or what it grows from changes,
// and culls them into the lists its draws read every frame.
//
// The cache holds a slot per patch of a window of n by n patches around the camera, the slot of a
// patch its absolute x and z modulo n, so the window moves over the slots as the camera moves and
// a patch keeps its slot while it stays in the window. validate finds for each slot the patch of
// the window it holds, the thinning level its nearest point takes and the key of what it grows
// from: the salt of the config and, on a terrain, the tiles that answer over the patch, their
// signatures (the serials of their heights, masks and control) and their morph. A slot whose
// patch, level or key changed gives its pages back to the free stack and is queued.
//
// generate makes the blades of a queued patch, a workgroup per patch: it walks the blocks of 2^k
// cells along each edge that cover the patch, k its level; each block picks one of its cells by a
// hash of the absolute block, recursively through the blocks of the levels below, so the blades
// of a coarser level are a subset of those of a finer one. A blade belongs to the patch of its
// cell, so the blades of a patch at a level are those of its cells that level keeps, whatever the
// level of the patches beside it, and a blade stands for the blocks above that picked it too, its
// level. Its ground is the height of the terrain (terrain_sample.wgsl) or the plane, and a field
// channel of the terrain, the materials of the ground of a terrain with a biome (the table of the
// config) and the slope and altitude ranges weigh whether it grows; the materials scale its
// height too. A blade takes the facing, height and lean of the clump it is in, the nearest center
// of a voronoi pattern of absolute cells of a clump edge, as much as the clump follow says, and
// the color and height of the variation over the world at its absolute place (grass_field.wgsl).
// Its stiffness in the wind is its own and its clump's, the phase of its swing that of its clump,
// so neighbouring clumps do not move in lockstep. The blades of a patch fill pages the workgroup
// takes from the free stack as it needs them.
//
// patches lists the pages of the slots whose patch is within the distance of the frame and in its
// frustum, and cull takes the blades of a listed page, a workgroup per page, and appends those
// that stay at their distance (grass_size) to the list of their level of detail of the mode of
// the frame, with their height and width there and their bend in the wind of the frame
// (grass_wind_bend), which every vertex of the draws reads. A view that culls by occlusion culls
// after its depth pyramid (gpu_hiz.c) is built from the depth of what it drew first this frame,
// from its camera of this frame: a patch whose box is behind the pyramid lists nothing, a blade
// whose bound is behind it is dropped, and both count in the stats of the packet. The blades that
// cast shadows (caster.w) are culled by the frustum whose side planes move out along the light by
// as far as the shadows reach (caster.z); a view projection of zero keeps every blade. Their
// counts do not add to those of the packet.
#include "include/terrain_sample.wgsl"
#include "include/grass.wgsl"
#include "include/grass_field.wgsl"
#include "include/math.wgsl"
#include "include/hiz_test.wgsl"

// The state of a slot of the cache (box_gpu_grass_slot_t)
struct GrassSlot {
    at: vec2i,              // Absolute x and z of its patch
    key: u32,               // Key of what its blades grew from
    flags: u32,             // 1 when it holds a patch, plus its thinning level times 2
    count: u32,             // Blades of the patch
    pages: u32,             // Pages they fill
    low: f32,               // Lowest local y of their bases
    high: f32,              // Highest local y of their bases
};

// The draws of the modes, a block of MODE_WORDS words per mode: the indirect draw arguments of
// each level, vertex count, instance count, first vertex and first instance, then the first
// instance of its lists and the instances a list holds; then the top of the free stack and the
// free stack, the pages of the cache no slot holds, from word STACK (box_gpu_grass_state_t)
struct GrassState {
    modes: array<atomic<u32>, 48>,
    top: atomic<i32>,
    visible: array<atomic<u32>, 9>,
    pad: array<u32, 6>,
    stack: array<u32>,
};

// The blades kept and drawn per level over the views of a packet, the patches and the blades
// culled by occlusion, then the patches made and their blades (box_gpu_grass_stats_t)
struct GrassStats {
    generated: array<atomic<u32>, 3>,
    drawn: array<atomic<u32>, 3>,
    culled: array<atomic<u32>, 2>,
    built: array<atomic<u32>, 2>,
    pad: array<u32, 2>,
};

@group(1) @binding(0) var<uniform> grass_config: GrassConfig;
@group(1) @binding(1) var<uniform> grass_frame: GrassFrame;
@group(1) @binding(2) var<storage, read_write> slots: array<GrassSlot>;
// The pages of each slot, cache.y per slot
@group(1) @binding(3) var<storage, read_write> table: array<u32>;
@group(1) @binding(4) var<storage, read_write> blades: array<GrassPacked>;
@group(1) @binding(5) var<storage, read_write> state: GrassState;
// The work of the passes (box_gpu_grass_work_t): the workgroups of the generate dispatch, then
// those of the cull dispatch of each mode, from word WORK_QUEUE the slots generate makes and from
// grass_work_list the pages of the patches cull takes per mode; read write by validate and
// patch, read only by generate and cull, which it dispatches
@group(1) @binding(6) var<storage, read_write> work: array<atomic<u32>>;
@group(1) @binding(7) var<storage, read> work_read: array<u32>;
// The signature of each slot of the tiles of the terrain (box_gpu_grass_terrain_t)
@group(1) @binding(8) var<storage, read> signatures: array<u32>;
// The blades of the lists of the modes: index in blades, height and width (pack2x16float) and
// their bend in the wind (pack2x16float of xy and zw)
@group(1) @binding(9) var<storage, read_write> instances: array<vec4u>;
@group(1) @binding(10) var<storage, read_write> stats: GrassStats;

// The depth pyramid of the view, farthest depths (reversed Z), grass_frame.hiz its size and levels
@group(2) @binding(0) var pyramid: texture_2d<f32>;

// The blocks, the blades so far, the pages and the bounds of the ground of the patch a generate
// workgroup makes, and whether the free stack ran out
var<workgroup> build_total: u32;
var<workgroup> build_count: atomic<u32>;
var<workgroup> build_pages: u32;
var<workgroup> build_failed: u32;
var<workgroup> build_table: array<u32, 256>;
var<workgroup> build_low: atomic<i32>;
var<workgroup> build_high: atomic<i32>;

// The blades of the page a cull workgroup reads it keeps per level and where their range of the
// list starts, those within the distance per level and those occlusion dropped
var<workgroup> cull_kept: array<atomic<u32>, 3>;
var<workgroup> cull_base: array<u32, 3>;
var<workgroup> cull_generated: array<atomic<u32>, 3>;
var<workgroup> cull_hidden: atomic<u32>;

// Invocations of a workgroup of the generate dispatch (BOX_GPU_GRASS_GROUP)
const GROUP: u32 = 128u;

// Words of the draws of a mode in the state
const MODE_WORDS: u32 = 16u;

// Words of the work before the queue of the slots generate makes, and word of the workgroups of
// the cull dispatch of mode 0
const WORK_QUEUE: u32 = 64u;
const WORK_CULL: u32 = 4u;

// Salts of the hashes of a cell
const SALT_PICK: u32 = 0x51a7u;
const SALT_PLACE: u32 = 0x3c6eu;
const SALT_CLUMP: u32 = 0x9e37u;

// Share of the turn toward the facing of its clump a blade of a fully following clump takes
const CLUMP_FACING: f32 = 0.85;

// Largest factor of the height of the blades of a clump
const CLUMP_HEIGHT: f32 = 0.35;

// Share of the stiffness of a blade that comes from its clump
const CLUMP_STIFFNESS: f32 = 0.5;

// Quanta per meter of the bounds of the ground of a patch
const BOUND_QUANTA: f32 = 64.0;

// Steps of the morph of a tile the key of a patch tells apart
const KEY_MORPH: f32 = 32.0;

// Most steps along an edge of a patch between the points its key samples the terrain at
const KEY_STEPS: f32 = 8.0;

// The cell the block of 2^k cells along each edge whose first cell is base picks for its blade.
fn grass_pick(base: vec2i, k: u32) -> vec2i {
    var c = base;
    for (var j = k; j > 0u; j--) {
        let q = grass_cell_hash(c >> vec2u(j), SALT_PICK + j, grass_config.config.z) & 3u;
        c += vec2i(i32(q & 1u), i32(q >> 1u)) << vec2u(j - 1u);
    }
    return c;
}

// The level of the blade of a cell picked by its block of level k: the highest level up to which
// every block above picks the block that holds it.
fn grass_level(c: vec2i, k: u32) -> u32 {
    var level = k;
    for (var j = k + 1u; j <= GRASS_THIN_LEVELS; j++) {
        let q = grass_cell_hash(c >> vec2u(j), SALT_PICK + j, grass_config.config.z) & 3u;
        let child = (c >> vec2u(j - 1u)) & vec2i(1);
        if (q != u32(child.x) + 2u * u32(child.y)) {
            break;
        }
        level = j;
    }
    return level;
}

// The side planes of the frustum of the frame, inward, normalized.
fn grass_planes() -> array<vec4f, 4> {
    let m = grass_frame.view_proj;
    let r0 = vec4f(m[0].x, m[1].x, m[2].x, m[3].x);
    let r1 = vec4f(m[0].y, m[1].y, m[2].y, m[3].y);
    let r3 = vec4f(m[0].w, m[1].w, m[2].w, m[3].w);
    var planes = array<vec4f, 4>(r3 + r0, r3 - r0, r3 + r1, r3 - r1);
    for (var i = 0u; i < 4u; i++) {
        planes[i] = planes[i] / max(length(planes[i].xyz), 1e-12);
        if (grass_frame.caster.w != 0.0) {
            planes[i].w += max(-grass_frame.caster.z * dot(planes[i].xyz, grass_frame.light.xyz),
                0.0);
        }
    }
    return planes;
}

// Whether a box is at least partly inside the side planes.
fn grass_box_visible(planes: array<vec4f, 4>, lo: vec3f, hi: vec3f) -> bool {
    for (var i = 0u; i < 4u; i++) {
        let p = planes[i];
        let v = select(lo, hi, p.xyz >= vec3f(0.0));
        if (dot(p.xyz, v) + p.w < 0.0) {
            return false;
        }
    }
    return true;
}

// Whether a sphere is at least partly inside the side planes.
fn grass_sphere_visible(planes: array<vec4f, 4>, c: vec3f, r: f32) -> bool {
    for (var i = 0u; i < 4u; i++) {
        if (dot(planes[i].xyz, c) + planes[i].w < -r) {
            return false;
        }
    }
    return true;
}

// Whether a box is behind the depth pyramid of the view: its eight corners give its screen
// rectangle and nearest depth. A box that reaches behind the camera, or a view without a pyramid,
// hides nothing.
fn grass_occluded(lo: vec3f, hi: vec3f) -> bool {
    if (grass_frame.hiz.z == 0u) {
        return false;
    }

    var a = vec2f(1.0);
    var b = vec2f(0.0);
    var depth = 0.0;
    for (var i = 0u; i < 8u; i++) {
        let corner = select(lo, hi, vec3<bool>((i & 1u) != 0u, (i & 2u) != 0u, (i & 4u) != 0u));
        let p = grass_frame.view_proj * vec4f(corner, 1.0);
        if (p.w <= 1e-6) {
            return false;
        }
        let ndc = p.xyz / p.w;
        let uv = vec2f(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
        a = min(a, uv);
        b = max(b, uv);
        depth = max(depth, ndc.z);
    }

    return hiz_hidden(a, b, depth, grass_frame.hiz);
}

// Whether a sphere is behind the depth pyramid of the view, cheaper than the box around it: each
// clip coordinate of its points lies within the radius times the length of its row of the view
// projection of that of its center, which bounds its screen rectangle and nearest depth. A sphere
// that reaches behind the camera, or a view without a pyramid, hides nothing. It reads the level
// whose texels are half the rectangle when it covers the rectangle with two by two texels, else
// the one above, whose texels are as large as it: four loads that do not wait on each other.
fn grass_sphere_occluded(c: vec3f, r: f32) -> bool {
    if (grass_frame.hiz.z == 0u) {
        return false;
    }

    let m = grass_frame.view_proj;
    let p = m * vec4f(c, 1.0);
    let e = r * vec4f(length(vec3f(m[0].x, m[1].x, m[2].x)), length(vec3f(m[0].y, m[1].y, m[2].y)),
        length(vec3f(m[0].z, m[1].z, m[2].z)), length(vec3f(m[0].w, m[1].w, m[2].w)));
    let w0 = p.w - e.w;
    let w1 = p.w + e.w;
    if (w0 <= 1e-6) {
        return false;
    }

    let near_ = (p.xyz + e.xyz) / w0;
    let far_ = (p.xyz + e.xyz) / w1;
    let low = min((p.xy - e.xy) / w0, (p.xy - e.xy) / w1);
    let high = max(near_.xy, far_.xy);
    let depth = max(near_.z, far_.z);
    let a = clamp(vec2f(low.x * 0.5 + 0.5, 0.5 - high.y * 0.5), vec2f(0.0), vec2f(1.0));
    let b = clamp(vec2f(high.x * 0.5 + 0.5, 0.5 - low.y * 0.5), vec2f(0.0), vec2f(1.0));
    if (depth >= 1.0 || any(b < a)) {
        return false;
    }

    let hiz = grass_frame.hiz;
    let size = vec2f(hiz.xy);
    let span = max((b.x - a.x) * size.x, (b.y - a.y) * size.y);
    var level = min(u32(max(ceil(log2(span)) - 1.0, 0.0)), hiz.z - 1u);
    var dims = max(hiz.xy >> vec2u(level), vec2u(1u));
    var ta = min(vec2u(a * vec2f(dims)), dims - 1u);
    var tb = min(vec2u(b * vec2f(dims)), dims - 1u);
    if (any(tb - ta > vec2u(1u)) && level + 1u < hiz.z) {
        level += 1u;
        dims = max(hiz.xy >> vec2u(level), vec2u(1u));
        ta = min(vec2u(a * vec2f(dims)), dims - 1u);
        tb = min(vec2u(b * vec2f(dims)), dims - 1u);
    }

    if (any(tb - ta > vec2u(1u))) {
        return false;
    }

    let far = min(
        min(textureLoad(pyramid, ta, i32(level)).r,
            textureLoad(pyramid, vec2u(tb.x, ta.y), i32(level)).r),
        min(textureLoad(pyramid, vec2u(ta.x, tb.y), i32(level)).r,
            textureLoad(pyramid, tb, i32(level)).r));
    return depth < far;
}

// Distance from the camera of the frame to the nearest point of a box.
fn grass_box_distance(lo: vec3f, hi: vec3f) -> f32 {
    let p = grass_frame.camera.xyz;
    return length(max(max(lo - p, p - hi), vec3f(0.0)));
}

// The clump of a blade: the hash of the nearest center of a voronoi pattern over the world and
// the distance to it in clump edges.
struct GrassClump {
    hash: u32,
    distance: f32,
};

// The clump of an absolute world x and z.
fn grass_clump(xz: vec2f) -> GrassClump {
    let size = max(grass_config.shape.x, 1e-3);
    let q = xz / size;
    let cell = vec2i(floor(q));
    var out = GrassClump(0u, 1e9);
    for (var y = -1; y <= 1; y++) {
        for (var x = -1; x <= 1; x++) {
            let n = cell + vec2i(x, y);
            let h = grass_cell_hash(n, SALT_CLUMP, grass_config.config.z);
            let center = vec2f(n) + vec2f(grass_unit(h), grass_unit(hash_pcg(h)));
            let d = length(q - center);
            if (d < out.distance) {
                out = GrassClump(h, d);
            }
        }
    }
    return out;
}

// The angle from a to b, -PI to PI.
fn grass_turn(a: f32, b: f32) -> f32 {
    let d = b - a;
    return d - TAU * round(d / TAU);
}

// The weight of a value in a range: 1 from r.x to r.y, fading to 0 over r.z beyond.
fn grass_range(r: vec4f, v: f32) -> f32 {
    let d = max(r.x - v, v - r.y);
    if (d <= 0.0) {
        return 1.0;
    }
    return select(0.0, saturate(1.0 - d / r.z), r.z > 0.0);
}

// The share of the density and the factor of the height of the blades on the materials of the
// ground: their weights times the entries of their slices in the table, the height weighed by the
// density each material grows.
fn grass_growth(control: TerrainSampleControl) -> vec2f {
    var density = 0.0;
    var height = 0.0;
    for (var k = 0u; k < 4u; k++) {
        let id = min(control.ids[k], 63u);
        let entry = grass_config.table[id / 2u];
        let e = select(entry.xy, entry.zw, (id & 1u) == 1u);
        let d = control.w[k] * e.x;
        density += d;
        height += d * e.y;
    }
    return vec2f(density, select(1.0, height / density, density > 0.0));
}

// The weight of the ground at a point of the terrain and the factor of the height of the blades
// there: the field channel and the materials first, as most cells of a Grass on a field or on a
// few materials do not grow and skip the height, then the altitude and the slope. x is 0 where
// nothing grows, z the local y of the ground.
fn grass_ground(tile: TerrainSampleTile, chance: f32) -> vec3f {
    var weight = 1.0;
    var tallness = 1.0;
    if (grass_config.config.x != 0u && terrain_sample_params.strides.z != 0u) {
        weight = terrain_sample_tile_mask(tile)[grass_config.config.x - 1u];
    }
    if (grass_config.growth.x != 0u && terrain_sample_controlled()) {
        let growth = grass_growth(terrain_sample_tile_control(tile));
        weight *= growth.x;
        tallness = growth.y;
    }
    if (chance >= weight) {
        return vec3f(0.0);
    }

    let h = terrain_sample_tile_height(tile);
    if (grass_config.altitude.w != 0.0) {
        weight *= grass_range(grass_config.altitude, h);
    }
    if (grass_config.slope.w != 0.0 && chance < weight) {
        let up = clamp(terrain_sample_tile_normal(tile).y, -1.0, 1.0);
        weight *= grass_range(grass_config.slope, degrees(acos(up)));
    }
    if (chance >= weight) {
        return vec3f(0.0);
    }
    return vec3f(weight, tallness, h + terrain_sample_params.origin.w);
}

// A blade generate made of a cell.
struct GrassMade {
    grows: bool,        // It stands on the ground, the weights grow it and it is tall enough
    blade: GrassBlade,
};

// Make the blade of a cell of a patch picked by its block of level k, at an offset from the
// corner of the patch, lo its local x and z. It takes the clump and the variation over the world
// at its absolute place, is taller toward the center of a clump and as tall as its clump, and
// takes the facing, lean and shade of the clump.
fn grass_make(at_patch: vec2i, lo: vec2f, c: vec2i, first: vec2i, k: u32) -> GrassMade {
    var out: GrassMade;
    let seed = grass_config.config.z;
    let h0 = grass_cell_hash(c, SALT_PLACE, seed);
    let h1 = hash_pcg(h0);
    let h2 = hash_pcg(h1);
    let h3 = hash_pcg(h2);
    let h4 = hash_pcg(h3);
    let h5 = hash_pcg(h4);
    let h6 = hash_pcg(h5);
    let h7 = hash_pcg(h6);
    let h8 = hash_pcg(h7);
    let h9 = hash_pcg(h8);
    let h10 = hash_pcg(h9);
    let h11 = hash_pcg(h10);
    let cell = GRASS_PATCH / f32(grass_config.config.w);
    let jitter = vec2f(grass_unit(h0), grass_unit(h1));
    let offset = (vec2f(c - first) + jitter) * cell;
    var ground = vec3f(1.0, 1.0, grass_config.ground.z);
    if (grass_config.config.y != 0u) {
        let tile = terrain_sample_find(at_patch * i32(GRASS_PATCH), offset);
        if (!tile.found) {
            return out;
        }
        ground = grass_ground(tile, grass_unit(h2));
        if (ground.x <= 0.0) {
            return out;
        }
    }

    let world = (vec2f(c) + jitter) * cell;
    let clump = grass_clump(world);
    let follow = saturate(grass_config.shape.y);
    let ch1 = hash_pcg(clump.hash ^ SALT_CLUMP);
    let ch2 = hash_pcg(ch1);
    let ch3 = hash_pcg(ch2);
    let ch4 = hash_pcg(ch3);
    let ch5 = hash_pcg(ch4);
    let ch6 = hash_pcg(ch5);
    let variation = grass_field_variation(world, grass_config.shape.z);
    let tall = mix(grass_unit(h3), grass_unit(ch1), follow) *
        mix(1.0, 1.0 - CLUMP_HEIGHT * saturate(clump.distance), follow);
    let blade = grass_config.blade;
    let height = mix(blade.x, blade.y, tall) * variation.w * ground.y * mix(0.7, 1.0, ground.x);
    if (height < 0.05 * blade.x) {
        return out;
    }

    let clump_yaw = grass_unit(ch2) * TAU;
    let own_yaw = grass_unit(h5) * TAU;
    let yaw = own_yaw + grass_turn(own_yaw, clump_yaw) * follow * CLUMP_FACING;
    let lean = mix(grass_unit(h6), grass_unit(ch3), follow);
    let shade = mix(0.75, 1.1, mix(grass_unit(h7), grass_unit(ch4), 0.5 * follow));
    let stiffness = mix(grass_unit(h11), grass_unit(ch6), CLUMP_STIFFNESS);
    let tint = (pack4x8unorm(vec4f(saturate(0.5 * variation.rgb), 0.0)) & 0xFFFFFFu) |
        grass_wind_bits(grass_unit(ch5), stiffness);
    let xz = lo + offset;
    out.grows = true;
    out.blade = GrassBlade(vec3f(xz.x, ground.z, xz.y), yaw, height,
        mix(blade.z, blade.w, grass_unit(h4)), lean, shade, grass_unit(h8),
        grass_unit(hash_pcg(bitcast<u32>(yaw))), grass_unit(h9) * 2.0 - 1.0, tint,
        clump.distance, grass_unit(h10), grass_level(c, k));
    return out;
}

// x modulo n, from 0 to n - 1.
fn grass_wrap(x: i32, n: i32) -> i32 {
    return ((x % n) + n) % n;
}

// The first word of the list of the pages cull takes of a mode in the work.
fn grass_work_list(mode: u32) -> u32 {
    let n = grass_config.cache.x;
    return WORK_QUEUE + n * n + mode * grass_config.cache.z;
}

// The key of what the blades of a patch grow from: the salt of the config and, on a terrain, at
// points across the patch no farther apart than a tile of the finest level, the tile that
// answers, its level, its signature and its morph.
fn grass_key(p: vec2i) -> u32 {
    var h = hash_pcg(grass_config.growth.y);
    if (grass_config.config.y == 0u) {
        return h | 1u;
    }

    let tile = max(terrain_sample_params.levels[0].size, 1e-3);
    let steps = u32(clamp(ceil(GRASS_PATCH / tile), 1.0, KEY_STEPS));
    let step = GRASS_PATCH / f32(steps);
    let count = arrayLength(&signatures);
    for (var j = 0u; j <= steps; j++) {
        for (var i = 0u; i <= steps; i++) {
            let t = terrain_sample_find(p * i32(GRASS_PATCH), vec2f(f32(i), f32(j)) * step);
            var v = 0u;
            if (t.found) {
                let signature = signatures[min(t.slot, count - 1u)];
                v = hash_pcg((t.slot + 1u) ^ hash_pcg(signature)) +
                    (t.level << 8u) + u32(round(t.morph * KEY_MORPH));
            }
            h = hash_pcg(h ^ v);
        }
    }
    return h | 1u;
}

// Give the pages of a slot back to the free stack.
fn grass_free(s: u32, pages: u32) {
    if (pages == 0u) {
        return;
    }

    let at = u32(atomicAdd(&state.top, i32(pages)));
    let stride = grass_config.cache.y;
    for (var j = 0u; j < pages; j++) {
        state.stack[at + j] = table[s * stride + j];
    }
}

// Find the patch of the window each slot holds, its level and its key, and queue the slots whose
// patch changed, after they gave their pages back. A slot whose patch is out of range holds none.
@compute @workgroup_size(64)
fn validate(@builtin(global_invocation_id) id: vec3u) {
    let n = grass_config.cache.x;
    if (id.x >= n * n) {
        return;
    }

    let s = id.x;
    let window = grass_frame.window.xy;
    let rel = vec2i(grass_wrap(i32(s % n) - window.x, i32(n)),
        grass_wrap(i32(s / n) - window.y, i32(n)));
    let p = window + rel;
    let lo = grass_frame.corner.xy + vec2f(rel) * GRASS_PATCH;
    let d = grass_box_distance(vec3f(lo.x, grass_config.ground.x, lo.y),
        vec3f(lo.x + GRASS_PATCH, grass_config.ground.y + grass_config.blade.y,
            lo.y + GRASS_PATCH));
    let slot = slots[s];
    let used = (slot.flags & 1u) != 0u;
    if (d >= grass_config.lod.y) {
        if (used) {
            grass_free(s, slot.pages);
            slots[s] = GrassSlot(vec2i(0), 0u, 0u, 0u, 0u, 0.0, 0.0);
        }
        return;
    }

    let k = u32(clamp(floor(grass_thin_from(d, grass_config.lod.x)), 0.0,
        f32(GRASS_THIN_LEVELS)));
    let key = grass_key(p);
    let flags = 1u | (k << 1u);
    if (used && all(slot.at == p) && slot.flags == flags && slot.key == key) {
        return;
    }

    if (used) {
        grass_free(s, slot.pages);
    }
    slots[s] = GrassSlot(p, key, flags, 0u, 0u, 0.0, 0.0);
    let at = atomicAdd(&work[0], 1u);
    atomicStore(&work[WORK_QUEUE + at], s);
}

// Take the pages the blades a generate workgroup made so far need from the free stack, by its
// first invocation. A stack that runs out leaves the blades beyond its pages out.
fn grass_reserve(s: u32) {
    let stride = grass_config.cache.y;
    let need = min((atomicLoad(&build_count) + GRASS_PAGE - 1u) / GRASS_PAGE, stride);
    if (need <= build_pages || build_failed != 0u) {
        return;
    }

    let more = need - build_pages;
    let old = atomicSub(&state.top, i32(more));
    if (old < i32(more)) {
        atomicAdd(&state.top, i32(more));
        build_failed = 1u;
        return;
    }

    for (var j = 0u; j < more; j++) {
        let page = state.stack[u32(old) - 1u - j];
        build_table[build_pages + j] = page;
        table[s * stride + build_pages + j] = page;
    }
    build_pages = need;
}

// Make the blades of a queued patch: a round makes a blade per invocation of the blocks that
// cover the patch, counts them in the workgroup and takes the pages they need, so the workgroups
// do not wait on each other for every blade.
@compute @workgroup_size(128)
fn generate(@builtin(workgroup_id) wg: vec3u, @builtin(local_invocation_index) local: u32) {
    let s = work_read[WORK_QUEUE + wg.x];
    let slot = slots[s];
    let k = slot.flags >> 1u;
    let cells = i32(grass_config.config.w);
    let first = slot.at * cells;
    let end = first + vec2i(cells);
    let b0 = first >> vec2u(k);
    let span = ((end - vec2i(1)) >> vec2u(k)) - b0 + vec2i(1);
    let columns = u32(span.x);
    let lo = grass_frame.corner.xy + vec2f(slot.at - grass_frame.window.xy) * GRASS_PATCH;
    if (local == 0u) {
        build_total = u32(span.x * span.y);
        build_pages = 0u;
        build_failed = 0u;
        atomicStore(&build_count, 0u);
        atomicStore(&build_low, 0x7fffffff);
        atomicStore(&build_high, -0x7fffffff);
    }

    let total = workgroupUniformLoad(&build_total);
    let rounds = (total + GROUP - 1u) / GROUP;
    for (var r = 0u; r < rounds; r++) {
        let i = r * GROUP + local;
        var made = GrassMade();
        if (i < total) {
            let b = (b0 + vec2i(i32(i % columns), i32(i / columns))) << vec2u(k);
            let c = grass_pick(b, k);
            if (all(c >= first) && all(c < end)) {
                made = grass_make(slot.at, lo, c, first, k);
            }
        }

        var at = 0u;
        if (made.grows) {
            at = atomicAdd(&build_count, 1u);
            let y = made.blade.position.y * BOUND_QUANTA;
            atomicMin(&build_low, i32(floor(y)));
            atomicMax(&build_high, i32(ceil(y)));
        }
        workgroupBarrier();

        if (local == 0u) {
            grass_reserve(s);
        }
        let pages = workgroupUniformLoad(&build_pages);
        if (made.grows && at < pages * GRASS_PAGE) {
            blades[build_table[at / GRASS_PAGE] * GRASS_PAGE + at % GRASS_PAGE] =
                grass_pack(made.blade);
        }
    }

    if (local == 0u) {
        let count = min(atomicLoad(&build_count), build_pages * GRASS_PAGE);
        slots[s].count = count;
        slots[s].pages = build_pages;
        slots[s].low = f32(atomicLoad(&build_low)) / BOUND_QUANTA;
        slots[s].high = f32(atomicLoad(&build_high)) / BOUND_QUANTA;
        atomicAdd(&stats.built[0], 1u);
        atomicAdd(&stats.built[1], count);
    }
}

// List the pages of a slot whose patch is in the window, within the distance of the frame, in its
// frustum and, for a view that culls by occlusion, not behind its depth pyramid, its box holding
// the blades standing on its ground, leaning in the wind, as wide as the thinning widens them.
@compute @workgroup_size(64)
fn patches(@builtin(global_invocation_id) id: vec3u) {
    let n = grass_config.cache.x;
    if (id.x >= n * n) {
        return;
    }

    let s = id.x;
    let slot = slots[s];
    let rel = slot.at - grass_frame.window.xy;
    if ((slot.flags & 1u) == 0u || slot.count == 0u || any(rel < vec2i(0)) ||
        any(rel >= vec2i(i32(n))))
    {
        return;
    }

    let blade = grass_config.blade;
    let lo = grass_frame.corner.xy + vec2f(rel) * GRASS_PATCH;
    let margin = blade.y + blade.w * GRASS_WIDEN_MAX;
    let lo3 = vec3f(lo.x, slot.low, lo.y);
    let hi3 = vec3f(lo.x + GRASS_PATCH, slot.high + blade.y * GRASS_WIND_BOUND,
        lo.y + GRASS_PATCH);
    if (grass_box_distance(lo3, hi3) >= grass_frame.camera.w ||
        !grass_box_visible(grass_planes(), lo3 - vec3f(margin), hi3 + vec3f(margin)))
    {
        return;
    }

    let mode = u32(grass_frame.window.z);
    if (grass_occluded(lo3 - vec3f(margin, 0.5 * blade.y, margin),
        hi3 + vec3f(margin, 0.0, margin)))
    {
        if (mode == 0u) {
            atomicAdd(&stats.culled[0], 1u);
        }
        return;
    }

    let at = atomicAdd(&work[WORK_CULL + mode * 4u], slot.pages);
    let list = grass_work_list(mode) + at;
    let stride = grass_config.cache.y;
    for (var j = 0u; j < slot.pages; j++) {
        let blades_in = min(slot.count - j * GRASS_PAGE, GRASS_PAGE);
        atomicStore(&work[list + j], table[s * stride + j] | ((blades_in - 1u) << 24u));
    }
}

// Cull the blades of a listed page into the lists of the mode of the frame: an invocation per
// blade, counted per level in the workgroup, which reserves the range of each level with a single
// atomic of the arguments of the draws.
fn grass_cull_page(page: u32, local: u32, counting: bool) {
    let mode = u32(grass_frame.window.z);
    let entry = work_read[grass_work_list(mode) + page];
    let count = (entry >> 24u) + 1u;
    if (local < GRASS_LODS) {
        atomicStore(&cull_kept[local], 0u);
        atomicStore(&cull_generated[local], 0u);
    }
    if (local == 0u) {
        atomicStore(&cull_hidden, 0u);
    }
    workgroupBarrier();

    let cap = grass_config.caps[mode];
    let pages = work_read[WORK_CULL + mode * 4u];
    var kept = false;
    var lod = 0u;
    var record = vec4u(0u);
    if (local < count && (!counting || pages > cap / GRASS_PAGE)) {
        let index = (entry & 0xffffffu) * GRASS_PAGE + local;
        let packed = blades[index];
        let b = grass_unpack(packed);
        let d = length(b.position - grass_frame.camera.xyz);
        let sized = grass_size(b, d);
        if (!counting && d < grass_frame.camera.w) {
            atomicAdd(&cull_generated[sized.lod], 1u);
        }
        let bound = select(0.6, GRASS_WIND_BOUND, grass_frame.wind.strength.x > 0.0);
        let center = b.position + vec3f(0.0, 0.5 * sized.height, 0.0);
        let radius = bound * sized.height + sized.width;
        if (sized.keep && grass_sphere_visible(grass_planes(), center, radius)) {
            if (grass_sphere_occluded(center, radius)) {
                atomicAdd(&cull_hidden, 1u);
            } else {
                kept = true;
                lod = sized.lod;
                if (!counting) {
                    let total = atomicLoad(&state.visible[mode * GRASS_LODS + lod]);
                    if (total > cap) {
                        let priority = grass_unit(hash_pcg(packed.a.w ^ hash_pcg(packed.b.y)));
                        kept = priority * f32(total) < f32(cap) - 4.0 * sqrt(f32(cap));
                    }
                    if (kept) {
                        let wind = grass_wind_bend(b);
                        record = vec4u(index, pack2x16float(vec2f(sized.height, sized.width)),
                            pack2x16float(wind.xy), pack2x16float(wind.zw));
                    }
                }
            }
        }
    }

    var at = 0u;
    if (kept) {
        at = atomicAdd(&cull_kept[lod], 1u);
    }
    workgroupBarrier();

    if (counting) {
        if (local < GRASS_LODS) {
            let n = atomicLoad(&cull_kept[local]);
            if (n != 0u) {
                atomicAdd(&state.visible[mode * GRASS_LODS + local], n);
            }
        }
        return;
    }
    if (local < GRASS_LODS) {
        let kept_count = atomicLoad(&cull_kept[local]);
        var base = 0u;
        if (kept_count != 0u) {
            let counter = mode * MODE_WORDS + local * 4u + 1u;
            base = atomicAdd(&state.modes[counter], kept_count);
            if (base + kept_count > cap) {
                atomicMin(&state.modes[counter], cap);
            }
        }
        cull_base[local] = base;
        if (mode == 0u && kept_count != 0u) {
            atomicAdd(&stats.drawn[local], min(kept_count, cap - min(base, cap)));
        }
        let generated = atomicLoad(&cull_generated[local]);
        if (mode == 0u && generated != 0u) {
            atomicAdd(&stats.generated[local], generated);
        }
    }
    if (mode == 0u && local == 0u) {
        let hidden = atomicLoad(&cull_hidden);
        if (hidden != 0u) {
            atomicAdd(&stats.culled[1], hidden);
        }
    }
    workgroupBarrier();

    let slot = cull_base[lod] + at;
    if (kept && slot < cap) {
        instances[grass_config.lists[mode] + lod * cap + slot] = record;
    }
}

@compute @workgroup_size(64)
fn count_visible(@builtin(workgroup_id) wg: vec3u, @builtin(local_invocation_index) local: u32) {
    grass_cull_page(wg.x, local, true);
}

@compute @workgroup_size(64)
fn cull(@builtin(workgroup_id) wg: vec3u, @builtin(local_invocation_index) local: u32) {
    grass_cull_page(wg.x, local, false);
}
