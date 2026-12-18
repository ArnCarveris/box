// A walk thread runs a candidate of a root scatter through the nodes of the program with a stack
// of frames. The relations of a node read the grid lists of the strata below its own, the imports
// and the candidates of its group, which earlier dispatches wrote, so the order in which threads
// and jobs run changes nothing. Each job writes only its own slabs of entries and records.
#include "include/terrain_sample.wgsl"
#include "include/pcg_hash.wgsl"

struct PcgPass {
    mode: u32,          // BOX_PCG_PASS_*
    stratum: u32,       // Stratum of a pre or walk dispatch
    first: u32,         // First word of the work ranges or the imports
    count: u32,         // Work ranges or imports
    threads: u32,       // Threads of the dispatch
    wide: u32,          // Threads of a row of workgroups
    jobs: u32,          // Jobs of the batch
    table: u32,         // First word of the jobs
};

@group(1) @binding(0) var<uniform> pass_: PcgPass;
@group(1) @binding(1) var<storage, read> inputs: array<u32>;
@group(1) @binding(2) var<storage, read_write> entries: array<u32>;
@group(1) @binding(3) var<storage, read_write> heads: array<atomic<u32>>;
@group(1) @binding(4) var<storage, read_write> out: array<atomic<u32>>;
@group(1) @binding(5) var<storage, read> gates: array<vec4f>;

const PI: f32 = 3.14159265358979;
const FIXED: f32 = 1024.0;
const NONE: u32 = 0xFFFFFFFFu;
const NO_LIMIT: f32 = 3.0e38;
const GRID: u32 = 16u;
const LISTS: u32 = 10u;
const HEAD_WORDS: u32 = 2560u;
const COUNTER_WORDS: u32 = 16u;
const RECORD_WORDS: u32 = 10u;
const ENTRY_WORDS: u32 = 10u;
const FIXED_WORDS: u32 = 18u;
const GROUND_STEPPED: u32 = 1u;
const GROUND_ROLL: u32 = 2u;
const GROUND_FLIP: u32 = 4u;
const GROUND_SKIRT: u32 = 8u;
const JOB_WORDS: u32 = 32u;
const WORK_WORDS: u32 = 20u;
const STACK: u32 = 12u;
const DEPTH: u32 = 8u;
const VISITS: u32 = 4096u;

const NODE_WORDS: u32 = 32u;
const OPTION_WORDS: u32 = 4u;
const ITEM_WORDS: u32 = 4u;
const WHEN_WORDS: u32 = 24u;
const REL_WORDS: u32 = 8u;
const KIND_WORDS: u32 = 4u;
const SHAPE_WORDS: u32 = 16u;
const MATERIAL_WORDS: u32 = 2u;

const H_NODES: u32 = 0u;
const H_OPTIONS: u32 = 2u;
const H_ITEMS: u32 = 3u;
const H_WHENS: u32 = 4u;
const H_RELS: u32 = 5u;
const H_KINDS: u32 = 6u;
const H_SHAPES: u32 = 7u;
const H_POINTS: u32 = 9u;
const H_MATERIALS: u32 = 10u;
const H_RULES: u32 = 11u;
const H_REGION: u32 = 13u;
const H_GRIDS: u32 = 16u;
const H_PLANE: u32 = 17u;
const H_PLANE_Y: u32 = 18u;

const N_OP: u32 = 0u;
const N_INDEX: u32 = 1u;
const N_STRATUM: u32 = 2u;
const N_GROUP: u32 = 3u;
const N_RANK: u32 = 4u;
const N_FLAGS: u32 = 5u;
const N_WHEN: u32 = 6u;
const N_EMIT_KIND: u32 = 7u;
const N_EMIT: u32 = 8u;
const N_CLASS: u32 = 9u;
const N_MASK: u32 = 10u;
const N_PRE_MASK: u32 = 11u;
const N_MATERIAL: u32 = 12u;
const N_MASK_HI: u32 = 13u;
const N_PRE_MASK_HI: u32 = 14u;
const N_ARGS: u32 = 16u;

const OP_SCATTER: u32 = 1u;
const OP_CLUSTER: u32 = 2u;
const OP_CHOICE: u32 = 3u;
const OP_PLACE: u32 = 4u;
const EMIT_RULE: u32 = 1u;
const EMIT_NODE: u32 = 2u;
const FLAG_GROUP_RELATION: u32 = 2u;
const FLAG_BROKEN: u32 = 4u;
const FLAG_POISSON: u32 = 8u;

const W_SLOPE: u32 = 0u;
const W_HEIGHT: u32 = 4u;
const W_EDGE: u32 = 8u;
const W_FIELD: u32 = 12u;
const W_CHANNEL: u32 = 16u;
const W_CHANCE: u32 = 17u;
const W_MATERIAL_MIN: u32 = 18u;
const W_MATERIALS: u32 = 19u;
const W_REL_FIRST: u32 = 20u;
const W_REL_COUNT: u32 = 21u;
const W_GRID: u32 = 22u;

const K_X: u32 = 0u;
const K_Z: u32 = 1u;
const K_TILE: u32 = 2u;
const K_COLUMNS: u32 = 3u;
const K_ROWS: u32 = 4u;
const K_OUTSIDE: u32 = 5u;
const K_REACH: u32 = 6u;
const K_EDGE: u32 = 7u;
const K_TILES: u32 = 8u;

const R_KIND: u32 = 0u;
const R_LO: u32 = 1u;
const R_HI: u32 = 2u;
const R_FADE: u32 = 3u;
const R_GROUP: u32 = 5u;
const R_REACH: u32 = 6u;
const R_TAG: u32 = 7u;

const S_KIND: u32 = 0u;
const S_WIDTH: u32 = 1u;
const S_COS: u32 = 2u;
const S_SIN: u32 = 3u;
const S_HALF: u32 = 4u;
const S_CENTER: u32 = 6u;
const S_ORIGIN: u32 = 8u;
const S_POINT_FIRST: u32 = 10u;
const S_POINT_COUNT: u32 = 11u;
const S_BOUNDS: u32 = 12u;

const SALT_X: u32 = 1u;
const SALT_Z: u32 = 2u;
const SALT_PRIORITY: u32 = 3u;
const SALT_KEEP: u32 = 4u;
const SALT_ITEM: u32 = 6u;
const SALT_YAW: u32 = 7u;
const SALT_SCALE: u32 = 8u;
const SALT_WHEN: u32 = 10u;
const SALT_COUNT: u32 = 11u;
const SALT_ANGLE: u32 = 12u;
const SALT_RADIUS: u32 = 13u;
const SALT_CHOICE: u32 = 14u;
const SALT_ID: u32 = 15u;
const SALT_RANK: u32 = 17u;
const PLACE_KEY: u32 = 0x91ACE5u;

const C_ENTRIES: u32 = 0u;
const C_RECORDS: u32 = 1u;
const C_CANDIDATES: u32 = 2u;
const C_THINNED: u32 = 3u;
const C_FILTERED: u32 = 4u;
const C_MISSING: u32 = 5u;
const C_OVERFLOW: u32 = 6u;

const LIST_IMPORT: u32 = 0u;
const LIST_PRE: u32 = 1u;

const F_RULE: u32 = 0u;
const F_CLUSTER: u32 = 1u;
const F_EMIT: u32 = 2u;

// A point a node runs on
struct Elem {
    lane: u32,
    lanes: u32,
    id: vec2u,          // Its id
    p: vec2f,           // X and z in the frame of the terrain
    origin: vec2u,      // Id of the candidate of the thinned group it derives from, 0 for none
    rank: u32,          // Rank of the production of the origin
    cell: u32,          // 1 for a lattice candidate, whose random values hash its cell
    seed: u32,          // Seed of its lattice
    ix: i32,            // Column of its cell
    iz: i32,            // Row of its cell
};

// A frame of the stack of a walk: a rule run on a point, a cluster deriving points from one, or a
// point handed to a rule or a node
struct Frame {
    kind: u32,          // F_*
    a: u32,             // The rule, the cluster node or EMIT_* of an emit
    b: u32,             // Next node of a rule, next point of a cluster, the rule or node of an emit
    n: u32,             // Nodes of a rule or points of a cluster
    depth: u32,         // Rules on the path
    e: Elem,            // The point
};

var<private> prog: u32;
var<private> job: u32;
var<private> jbase: u32;
var<private> cls: u32;
var<private> level: u32;
var<private> stratum: u32;
var<private> mode: u32;
var<private> core: vec4f;
var<private> grid: vec3f;
var<private> ebase: u32;
var<private> ecap: u32;
var<private> rbase: u32;
var<private> rcap: u32;
var<private> hbase: u32;
var<private> need: f32;
var<private> pre: f32;
var<private> plane: bool;
var<private> plane_y: f32;
var<private> region: u32;
var<private> stack: array<Frame, STACK>;
var<private> sp: u32;

fn P(i: u32) -> u32 {
    return inputs[prog + i];
}

fn PF(i: u32) -> f32 {
    return bitcast<f32>(inputs[prog + i]);
}

fn J(i: u32) -> u32 {
    return inputs[jbase + i];
}

fn JF(i: u32) -> f32 {
    return bitcast<f32>(inputs[jbase + i]);
}

fn node_at(n: u32) -> u32 {
    return P(H_NODES) + n * NODE_WORDS;
}

fn count_add(c: u32, v: u32) {
    atomicAdd(&out[rbase + c], v);
}

// Load the job of a thread
fn job_load(j: u32, pass_mode: u32) {
    job = j;
    jbase = pass_.table + j * JOB_WORDS;
    prog = J(0u);
    cls = J(1u);
    core = vec4f(JF(4u), JF(5u), JF(6u), JF(7u));
    ebase = J(8u);
    ecap = J(9u);
    rbase = J(10u);
    rcap = J(11u);
    grid = vec3f(JF(12u), JF(13u), JF(14u));
    level = J(15u);
    hbase = j * HEAD_WORDS;
    mode = pass_mode;
    stratum = pass_.stratum;
    need = JF(16u + min(stratum, 7u));
    pre = JF(24u + min(stratum, 7u));
    plane = P(H_PLANE) != 0u;
    plane_y = PF(H_PLANE_Y);
}

// Whether a point is within a rectangle grown by a margin
fn within(p: vec2f, r: vec4f, m: f32) -> bool {
    return p.x >= r.x - m && p.y >= r.y - m && p.x < r.z + m && p.y < r.w + m;
}

// Weight of a value in a range of four words: min, max, fade, on
fn range_weight(w: u32, v: f32) -> f32 {
    if (P(w + 3u) == 0u) {
        return 1.0;
    }

    return range_value(PF(w), PF(w + 1u), PF(w + 2u), v);
}

fn range_value(lo: f32, hi: f32, fade: f32, v: f32) -> f32 {
    var d = 0.0;
    if (v < lo) {
        d = lo - v;
    } else if (v > hi) {
        d = v - hi;
    }

    if (d <= 0.0) {
        return 1.0;
    }

    if (fade > 0.0) {
        return max(1.0 - d / fade, 0.0);
    }

    return 0.0;
}

// A random value of a point
fn elem_random(e: Elem, salt: u32) -> f32 {
    if (e.cell != 0u) {
        return pcg_unit(pcg_cell(e.seed, e.ix, e.iz, salt));
    }

    return pcg_random(e.id, salt);
}

// The absolute position of a point of the frame of the terrain, whole meters and the rest
fn sample_at(p: vec2f) -> TerrainSampleTile {
    if (plane) {
        var t: TerrainSampleTile;
        t.found = true;
        return t;
    }

    let q = terrain_sample_params.origin.xy + p;
    let w = floor(q);
    return terrain_sample_level(level, terrain_sample_params.origin_whole.xy + vec2i(w), q - w);
}

// Whether a point of the frame of the terrain lies outside a bounded terrain, which has no ground
fn outside(p: vec2f) -> bool {
    return !plane && terrain_sample_params.origin.z > 0.0 &&
        any(abs(p) > vec2f(terrain_sample_params.origin.z, terrain_sample_params.extent_z));
}

// Height of the finest tile that draws at a point, else of the tile of the level of the job
fn surface_height(p: vec2f, tile: TerrainSampleTile) -> f32 {
    if (plane) {
        return plane_y;
    }

    let q = terrain_sample_params.origin.xy + p;
    let w = floor(q);
    let s = terrain_sample(terrain_sample_params.origin_whole.xy + vec2i(w), q - w);
    if (s.found) {
        return s.height;
    }

    return terrain_sample_tile_height(tile);
}

// Height of a tile at its point in the frame of the terrain, 0 on the plane
fn ground_height(tile: TerrainSampleTile) -> f32 {
    if (plane) {
        return 0.0;
    }

    return terrain_sample_tile_height(tile);
}

// Normal of a tile at its point, up on the plane
fn ground_normal(tile: TerrainSampleTile) -> vec3f {
    if (plane) {
        return vec3f(0.0, 1.0, 0.0);
    }

    return terrain_sample_tile_normal(tile);
}

fn segment_distance(p: vec2f, a: vec2f, b: vec2f) -> f32 {
    let pa = p - a;
    let ba = b - a;
    let len2 = dot(ba, ba);
    var h = 0.0;
    if (len2 > 1e-12) {
        h = clamp(dot(pa, ba) / len2, 0.0, 1.0);
    }

    return length(pa - ba * h);
}

fn ellipse_distance(q: vec2f, half: vec2f) -> f32 {
    let r = max(half, vec2f(1e-4));
    let p = abs(q);
    let k = r.x * r.x - r.y * r.y;
    var t = vec2f(0.70710678);
    for (var i = 0; i < 8; i++) {
        let e = vec2f(k * t.x * t.x * t.x / r.x, -k * t.y * t.y * t.y / r.y);
        let rr = length(r * t - e);
        let qq = length(p - e);
        if (qq < 1e-9) {
            break;
        }

        t = clamp(((p - e) * rr / qq + e) / r, vec2f(0.0), vec2f(1.0));
        t = t / max(length(t), 1e-12);
    }

    let d = length(p - r * t);
    let n = p / r;
    if (dot(n, n) < 1.0) {
        return -d;
    }

    return d;
}

// Signed distance to a shape, negative inside
fn shape_distance(s: u32, p: vec2f) -> f32 {
    let kind = P(s + S_KIND);
    let width = PF(s + S_WIDTH);
    let origin = vec2f(f32(bitcast<i32>(P(s + S_ORIGIN))),
        f32(bitcast<i32>(P(s + S_ORIGIN + 1u)))) / FIXED;
    var result = 1e30;
    if (kind == 2u || kind == 3u) {
        let c = PF(s + S_COS);
        let sn = PF(s + S_SIN);
        let r = p - origin - vec2f(PF(s + S_CENTER), PF(s + S_CENTER + 1u));
        let q = vec2f(r.x * c + r.y * sn, r.y * c - r.x * sn);
        let half = vec2f(PF(s + S_HALF), PF(s + S_HALF + 1u));
        if (kind == 2u) {
            result = ellipse_distance(q, half);
        } else {
            let e = abs(q) - half;
            result = length(max(e, vec2f(0.0))) + min(max(e.x, e.y), 0.0);
        }

        if (width > 0.0) {
            result = abs(result) - 0.5 * width;
        }

        return result;
    }

    let polygon = kind == 0u;
    let first = P(H_POINTS) + 2u * P(s + S_POINT_FIRST);
    let n = P(s + S_POINT_COUNT);
    let q = p - origin;
    let stride = select(2u, 4u, kind == 4u);
    var scale = 1.0;
    var inside = false;
    var i = 0u;
    loop {
        if (!(i + 1u < n || (polygon && i < n))) {
            break;
        }

        let j = select(i + 1u, 0u, i + 1u >= n);
        let u = first + stride * i;
        let v = first + stride * j;
        let a = vec2f(PF(u), PF(u + 1u));
        let b = vec2f(PF(v), PF(v + 1u));
        let d = segment_distance(q, a, b);
        if (d < result && kind == 4u) {
            let ab = b - a;
            let t = clamp(dot(q - a, ab) / max(dot(ab, ab), 1e-12), 0.0, 1.0);
            scale = mix(PF(u + 2u), PF(v + 2u), t);
        }
        result = min(result, d);
        if (polygon && ((a.y > q.y) != (b.y > q.y))) {
            let t = (q.y - a.y) / (b.y - a.y);
            if (q.x < a.x + t * (b.x - a.x)) {
                inside = !inside;
            }
        }

        i = i + 1u;
    }

    if (width > 0.0) {
        result = result - 0.5 * width * scale;
    } else if (inside) {
        result = -result;
    }

    return result;
}

// Smallest distance from a point to the bounds of a shape
fn shape_bound(s: u32, p: vec2f) -> f32 {
    let lo = vec2f(f32(bitcast<i32>(P(s + S_BOUNDS))), f32(bitcast<i32>(P(s + S_BOUNDS + 1u))));
    let hi = vec2f(f32(bitcast<i32>(P(s + S_BOUNDS + 2u))),
        f32(bitcast<i32>(P(s + S_BOUNDS + 3u))));
    let d = max(max(lo / FIXED - p, p - hi / FIXED), vec2f(0.0));
    return length(d);
}

// Signed distance to the region of the area, negative inside
fn area_distance(p: vec2f) -> f32 {
    if (P(H_REGION) == 0u) {
        return -1e30;
    }

    return shape_distance(P(H_SHAPES), p);
}

// Signed distance to the region of the element of a thread, negative inside: the area, or a
// rectangle or band of the layout from the words of its work range
fn region_distance(p: vec2f) -> f32 {
    let kind = select(0u, inputs[region + 8u], region != 0u);
    if (kind == 0u) {
        return area_distance(p);
    }

    var base = 0.0;
    if (kind == 1u) {
        let d = p - vec2f(bitcast<f32>(inputs[region + 11u]), bitcast<f32>(inputs[region + 12u]));
        let u = vec2f(bitcast<f32>(inputs[region + 13u]), bitcast<f32>(inputs[region + 14u]));
        let h = vec2f(bitcast<f32>(inputs[region + 15u]), bitcast<f32>(inputs[region + 16u]));
        let e = abs(vec2f(dot(d, u), dot(d, vec2f(-u.y, u.x)))) - h;
        base = length(max(e, vec2f(0.0))) + min(max(e.x, e.y), 0.0);
    } else {
        base = area_distance(p);
    }

    let band = vec2f(bitcast<f32>(inputs[region + 17u]), bitcast<f32>(inputs[region + 18u]));
    if (band.x == 0.0 && band.y >= 1e38) {
        return base;
    }

    let lo = band.x + base;
    let hi = -base - band.y;
    return select(lo, hi, band.y < 1e38 && hi > lo);
}

// Summed weight of the palette slices of a mask under a point, negative where unknown
fn material_weight(mask: u32, tile: TerrainSampleTile) -> f32 {
    if (!terrain_sample_controlled()) {
        return -1.0;
    }

    let m = P(H_MATERIALS) + (mask - 1u) * MATERIAL_WORDS;
    let c = terrain_sample_tile_control(tile);
    var w = 0.0;
    for (var i = 0u; i < 4u; i++) {
        let id = c.ids[i];
        if (id < 64u && (P(m + id / 32u) & (1u << (id % 32u))) != 0u) {
            w = w + c.w[i];
        }
    }

    return w;
}

// Whether an object of a thinned group has a higher priority than a candidate
fn higher(o_origin: vec2u, o_rank: u32, origin: vec2u, rank: u32) -> bool {
    if (o_rank != rank) {
        return o_rank < rank;
    }

    let a = pcg_hash(o_origin, SALT_RANK, 0u);
    let b = pcg_hash(origin, SALT_RANK, 0u);
    if (a.y != b.y) {
        return a.y > b.y;
    }

    if (a.x != b.x) {
        return a.x > b.x;
    }

    if (o_origin.y != origin.y) {
        return o_origin.y > origin.y;
    }

    return o_origin.x > origin.x;
}

fn cell_of(p: vec2f) -> vec2u {
    let c = vec2i(floor((p - grid.xy) / grid.z));
    return vec2u(clamp(c, vec2i(0), vec2i(i32(GRID) - 1)));
}

// Weight of a relation to placed objects of a kind at a point, negative while unknown
fn relation_objects(r: u32, n: u32, e: Elem) -> f32 {
    let kind = P(r + R_KIND);
    let radius = PF(P(H_KINDS) + kind * KIND_WORDS);
    let reach = PF(r + R_REACH);
    let group_rel = P(r + R_GROUP) != 0u;
    let t = P(n + N_STRATUM);
    let group = P(n + N_GROUP);
    let lo = PF(r + R_LO);
    let fade = PF(r + R_FADE);
    var origin = e.origin;
    var rank = e.rank;
    if (all(origin == vec2u(0u))) {
        origin = e.id;
        rank = P(n + N_RANK);
    }

    let word = kind / 32u;
    let bit = 1u << (kind % 32u);
    let c0 = cell_of(e.p - vec2f(reach));
    let c1 = cell_of(e.p + vec2f(reach));
    var nearest = 1e30;
    var thin = 1.0;
    var visits = 0u;
    let lists = 2u + min(t, 8u);
    for (var l = 0u; l < lists; l++) {
        if (l == LIST_PRE && !group_rel) {
            continue;
        }

        for (var cz = c0.y; cz <= c1.y; cz++) {
            for (var cx = c0.x; cx <= c1.x; cx++) {
                var i = atomicLoad(&heads[hbase + (l * GRID + cz) * GRID + cx]);
                loop {
                    if (i == NONE || visits >= VISITS) {
                        break;
                    }

                    visits = visits + 1u;
                    let o = i * ENTRY_WORDS;
                    i = entries[o + 9u];
                    if ((entries[o + 2u + word] & bit) == 0u) {
                        continue;
                    }

                    let olevel = entries[o + 8u];
                    let pre_peer = l == LIST_PRE;
                    if (l == LIST_IMPORT && olevel > t) {
                        continue;
                    }

                    if (pre_peer && (olevel != t + 1u || entries[o + 7u] != group)) {
                        continue;
                    }

                    let q = vec2f(bitcast<f32>(entries[o]), bitcast<f32>(entries[o + 1u]));
                    let d = max(length(q - e.p) - radius, 0.0);
                    if (d > reach) {
                        continue;
                    }

                    if (!pre_peer) {
                        nearest = min(nearest, d);
                        continue;
                    }

                    let oo = vec2u(entries[o + 4u], entries[o + 5u]);
                    if (any(oo != origin) && higher(oo, entries[o + 6u], origin, rank)) {
                        thin = min(thin, range_value(lo, NO_LIMIT, fade, d));
                    }
                }
            }
        }
    }

    return range_value(lo, PF(r + R_HI), fade, nearest) * thin;
}

// Weight of a relation to the shapes of an area kind at a point
fn relation_shapes(r: u32, e: Elem) -> f32 {
    let k = P(H_KINDS) + P(r + R_KIND) * KIND_WORDS;
    let radius = PF(k);
    let first = P(k + 1u);
    let count = P(k + 2u);
    let reach = PF(r + R_REACH) + 2.0 / FIXED + 1e-6 * max(abs(e.p.x), abs(e.p.y));
    var nearest = 1e30;
    for (var i = 0u; i < count && nearest > 0.0; i++) {
        let s = P(H_SHAPES) + (first + i) * SHAPE_WORDS;
        let bound = shape_bound(s, e.p);
        if (bound > reach || bound - radius >= nearest) {
            continue;
        }

        nearest = min(nearest, shape_distance(s, e.p) - radius);
    }

    return range_value(PF(r + R_LO), PF(r + R_HI), PF(r + R_FADE), max(nearest, 0.0));
}

// Whether a tile of a kind grid passes (1), is of an excluded kind (2) or neither (0); a tile
// outside the grid passes when the grid lists no kinds
fn kind_tile(k: u32, x: i32, z: i32) -> u32 {
    let columns = i32(P(k + K_COLUMNS));
    let rows = i32(P(k + K_ROWS));
    if (x < 0 || z < 0 || x >= columns || z >= rows) {
        return P(k + K_OUTSIDE);
    }

    let i = u32(z * columns + x);
    return (P(k + K_TILES + i / 16u) >> ((i % 16u) * 2u)) & 3u;
}

// Weight of a kind grid at a point: 1 on a tile that passes, else fading to 0 over its edge
// around the tiles that do
fn kind_weight(k: u32, p: vec2f) -> f32 {
    let size = PF(k + K_TILE);
    let columns = i32(P(k + K_COLUMNS));
    let rows = i32(P(k + K_ROWS));
    let fx = clamp((p.x - PF(k + K_X)) / size + f32(columns) * 0.5, -1.0e9, 1.0e9);
    let fz = clamp((p.y - PF(k + K_Z)) / size + f32(rows) * 0.5, -1.0e9, 1.0e9);
    let cx = i32(floor(fx));
    let cz = i32(floor(fz));
    let t = kind_tile(k, cx, cz);
    let r = i32(P(k + K_REACH));
    if (t == 2u) {
        return 0.0;
    }

    if (t == 1u) {
        return 1.0;
    }

    if (r == 0 || cx < -r - 1 || cz < -r - 1 || cx > columns + r || cz > rows + r) {
        return 0.0;
    }

    let edge = PF(k + K_EDGE);
    var best = edge;
    for (var dz = -r; dz <= r; dz++) {
        for (var dx = -r; dx <= r; dx++) {
            let tx = cx + dx;
            let tz = cz + dz;
            let ox = max(max(f32(tx) - fx, fx - f32(tx) - 1.0), 0.0);
            let oz = max(max(f32(tz) - fz, fz - f32(tz) - 1.0), 0.0);
            let d = sqrt(ox * ox + oz * oz) * size;
            if (d < best && kind_tile(k, tx, tz) == 1u) {
                best = d;
            }
        }
    }

    return 1.0 - best / edge;
}

// Weight of the condition of a node at a point, negative where the ground is not known
fn when_weight(n: u32, e: Elem) -> f32 {
    let material = P(n + N_MATERIAL);
    let when = P(n + N_WHEN);
    let tile = sample_at(e.p);
    if (!tile.found) {
        if (outside(e.p)) {
            return 0.0;
        }

        if (e.lane == 0u) {
            count_add(C_MISSING, 1u);
        }
        return -1.0;
    }

    var w = 1.0;
    if (material != 0u) {
        w = material_weight(material, tile);
    }

    if (w <= 0.0 || when == 0u) {
        return w;
    }

    let c = P(H_WHENS) + (when - 1u) * WHEN_WORDS;
    w = w * range_weight(c + W_HEIGHT, ground_height(tile)) * PF(c + W_CHANCE);
    if (w > 0.0 && P(c + W_SLOPE + 3u) != 0u) {
        let ny = clamp(ground_normal(tile).y, -1.0, 1.0);
        w = w * range_weight(c + W_SLOPE, acos(ny) * 180.0 / PI);
    }

    let channel = P(c + W_CHANNEL);
    if (w > 0.0 && channel != 0u) {
        if (plane) {
            return 0.0;
        }

        w = w * range_weight(c + W_FIELD, terrain_sample_tile_mask(tile)[channel - 1u]);
    }

    let grid = P(c + W_GRID);
    if (w > 0.0 && grid != 0u) {
        w = w * kind_weight(P(H_GRIDS) + grid - 1u, e.p);
    }

    let materials = P(c + W_MATERIALS);
    if (w > 0.0 && materials != 0u) {
        let m = material_weight(materials, tile);
        if (m < 0.0) {
            return -1.0;
        }

        w = select(0.0, w * min(m, 1.0), m >= PF(c + W_MATERIAL_MIN));
    }

    if (w > 0.0 && P(c + W_EDGE + 3u) != 0u) {
        w = w * range_weight(c + W_EDGE, -region_distance(e.p));
    }

    let first = P(c + W_REL_FIRST);
    let count = P(c + W_REL_COUNT);
    let own = mode == 2u && P(n + N_STRATUM) == stratum;
    for (var i = 0u; i < count && w > 0.0; i++) {
        let r = P(H_RELS) + (first + i) * REL_WORDS;
        if (own && P(r + R_GROUP) != 0u) {
            continue;
        }

        var o = 1.0;
        if (P(r + R_TAG) != 0u) {
            o = relation_objects(r, n, e);
        } else {
            o = relation_shapes(r, e);
        }

        w = w * o;
    }

    return w;
}

// Whether the condition of a node keeps a point, which becomes the origin of its group
fn when_keep(n: u32, e: ptr<function, Elem>) -> bool {
    var keep = true;
    if (P(n + N_MATERIAL) != 0u || P(n + N_WHEN) != 0u) {
        let w = when_weight(n, *e);
        let salt = SALT_WHEN + 16u * P(n + N_INDEX);
        keep = w >= 1.0 || (w > 0.0 && elem_random(*e, salt) < w);
    }

    if (keep && (P(n + N_FLAGS) & FLAG_GROUP_RELATION) != 0u && all((*e).origin == vec2u(0u))) {
        (*e).origin = (*e).id;
        (*e).rank = P(n + N_RANK);
    }

    return keep;
}

fn push(f: Frame) {
    if (sp >= STACK) {
        count_add(C_OVERFLOW, 1u);
        return;
    }

    stack[sp] = f;
    sp = sp + 1u;
}

fn push_emit(kind: u32, value: u32, e: Elem, depth: u32) {
    var f: Frame;
    f.kind = F_EMIT;
    f.a = kind;
    f.b = value;
    f.depth = depth;
    f.e = e;
    push(f);
}

// Add an entry to a list of the grid of the job
fn entry_add(list: u32, p: vec2f, item: u32, e: Elem, group: u32, lvl: u32) {
    let idx = atomicAdd(&out[rbase + C_ENTRIES], 1u);
    if (idx >= ecap) {
        count_add(C_OVERFLOW, 1u);
        return;
    }

    let i = ebase + idx;
    let o = i * ENTRY_WORDS;
    entries[o] = bitcast<u32>(p.x);
    entries[o + 1u] = bitcast<u32>(p.y);
    entries[o + 2u] = P(item + 2u);
    entries[o + 3u] = P(item + 3u);
    entries[o + 4u] = e.origin.x;
    entries[o + 5u] = e.origin.y;
    entries[o + 6u] = e.rank;
    entries[o + 7u] = group;
    entries[o + 8u] = lvl;
    let c = cell_of(p);
    entries[o + 9u] = atomicExchange(&heads[hbase + (list * GRID + c.y) * GRID + c.x], i);
}

// Place an instance of a place node at a point: a record where the job owns it, an entry where
// the strata above read it
fn place(n: u32, e: Elem) {
    let a = n + N_ARGS;
    let index = P(n + N_INDEX);
    let group = P(n + N_GROUP);
    let salt = 16u * index;
    let records = mode == 3u && within(e.p, core, 0.0);
    let listed = (mode == 3u && within(e.p, core, need)) ||
        (mode == 2u && group != 0u && within(e.p, core, pre));
    if (!records && !listed) {
        return;
    }

    var r = elem_random(e, SALT_ITEM + salt) * PF(a + 2u);
    var pick = NONE;
    let first = P(a);
    let count = P(a + 1u);
    for (var k = 0u; k < count; k++) {
        let iw = PF(P(H_ITEMS) + (first + k) * ITEM_WORDS);
        if (iw <= 0.0) {
            continue;
        }

        pick = k;
        r = r - iw;
        if (r < 0.0) {
            break;
        }
    }

    if (pick == NONE) {
        return;
    }

    let item = P(H_ITEMS) + (first + pick) * ITEM_WORDS;
    let lvl = P(n + N_STRATUM) + 1u;
    if (listed && (P(item + 2u) | P(item + 3u)) != 0u) {
        entry_add(select(2u + stratum, LIST_PRE, mode == 2u), e.p, item, e, group, lvl);
    }

    if (!records) {
        return;
    }

    let tile = sample_at(e.p);
    if (!tile.found) {
        if (!outside(e.p)) {
            count_add(C_MISSING, 1u);
        }

        return;
    }

    let align = clamp(PF(a + 3u), 0.0, 1.0);
    let yaw = elem_random(e, SALT_YAW + salt) * PF(a + 4u) * PI / 180.0;
    let t = elem_random(e, SALT_SCALE + salt);
    var scale = PF(a + 5u) + (PF(a + 6u) - PF(a + 5u)) * t;
    if (PF(a + 8u) > 0.0) {
        scale *= mix(PF(a + 9u), 1.0, smoothstep(0.0, PF(a + 8u), -region_distance(e.p)));
    }
    var nrm = vec3f(0.0, 1.0, 0.0);
    if (align > 0.0) {
        let m = mix(nrm, ground_normal(tile), align);
        if (length(m) > 1e-6) {
            nrm = normalize(m);
        }
    }

    let cy = cos(yaw);
    let sy = sin(yaw);
    let nx = clamp(nrm.x * cy - nrm.z * sy, -1.0, 1.0);
    let nz = nrm.x * sy + nrm.z * cy;
    let y = surface_height(e.p, tile) - PF(a + 7u);
    let id = pcg_hash(e.id, index, PLACE_KEY);
    let slot = atomicAdd(&out[rbase + C_RECORDS], 1u);
    if (slot >= rcap) {
        count_add(C_OVERFLOW, 1u);
        return;
    }

    let o = rbase + COUNTER_WORDS + slot * RECORD_WORDS;
    atomicStore(&out[o], bitcast<u32>(e.p.x));
    atomicStore(&out[o + 1u], bitcast<u32>(y));
    atomicStore(&out[o + 2u], bitcast<u32>(e.p.y));
    atomicStore(&out[o + 3u], bitcast<u32>(atan2(nz, nrm.y)));
    atomicStore(&out[o + 4u], bitcast<u32>(yaw));
    atomicStore(&out[o + 5u], bitcast<u32>(asin(-nx)));
    atomicStore(&out[o + 6u], bitcast<u32>(scale));
    atomicStore(&out[o + 7u], P(item + 1u));
    atomicStore(&out[o + 8u], id.x);
    atomicStore(&out[o + 9u], id.y);
}

// Run a node on a point: place it, or push what derives from it
fn run_node(node: u32, e: Elem, depth: u32) {
    let n = node_at(node);
    let op = P(n + N_OP);
    let b = cls * 8u + stratum;
    let slots = select(vec2u(N_MASK, N_MASK_HI), vec2u(N_PRE_MASK, N_PRE_MASK_HI), mode == 2u);
    let mask = P(n + select(slots.x, slots.y, b >= 32u));
    if ((P(n + N_FLAGS) & FLAG_BROKEN) != 0u || P(n + N_STRATUM) > stratum ||
        (mask & (1u << (b & 31u))) == 0u)
    {
        return;
    }

    if (op == OP_PLACE) {
        if (e.lane != 0u) {
            return;
        }

        var cur = e;
        if (when_keep(n, &cur)) {
            place(n, cur);
        }
    } else if (op == OP_CLUSTER) {
        let lo = P(n + N_ARGS);
        let hi = max(P(n + N_ARGS + 1u), lo);
        let salt = SALT_COUNT + 16u * P(n + N_INDEX);
        let c = min(lo + u32(elem_random(e, salt) * f32(hi - lo + 1u)), hi);
        var f: Frame;
        f.kind = F_CLUSTER;
        f.a = node;
        f.b = e.lane % max(c, 1u);
        f.n = c;
        f.depth = depth;
        f.e = e;
        push(f);
    } else if (op == OP_CHOICE) {
        let a = n + N_ARGS;
        var r = elem_random(e, SALT_CHOICE + 16u * P(n + N_INDEX)) * PF(a + 2u);
        var pick = NONE;
        for (var k = 0u; k < P(a + 1u); k++) {
            pick = k;
            r = r - PF(P(H_OPTIONS) + (P(a) + k) * OPTION_WORDS);
            if (r < 0.0) {
                break;
            }
        }

        var next = e;
        if (pick == NONE || !when_keep(n, &next)) {
            return;
        }

        next.id = pcg_hash(e.id, P(n + N_INDEX), 1u);
        next.cell = 0u;
        let o = P(H_OPTIONS) + (P(a) + pick) * OPTION_WORDS;
        push_emit(P(o + 1u), P(o + 2u), next, depth);
    }
}

// Derive the next point of a cluster and hand it on when its condition keeps it
fn cluster_point(node: u32, parent: Elem, k: u32, count: u32, depth: u32) {
    let n = node_at(node);
    let index = P(n + N_INDEX);
    var child: Elem;
    child.lanes = 1u;
    if (parent.lanes > count) {
        child.lane = parent.lane / count;
        child.lanes += (parent.lanes - 1u - k) / count;
    }

    child.id = pcg_hash(parent.id, index, k + 1u);
    child.origin = parent.origin;
    child.rank = parent.rank;
    child.cell = 0u;
    let a = pcg_random(child.id, SALT_ANGLE) * 2.0 * PI;
    let r = PF(n + N_ARGS + 2u) * sqrt(pcg_random(child.id, SALT_RADIUS));
    child.p = parent.p + r * vec2f(cos(a), sin(a));
    if (region_distance(child.p) >= 0.0 || !when_keep(n, &child)) {
        return;
    }

    push_emit(P(n + N_EMIT_KIND), P(n + N_EMIT), child, depth);
}

// Run what derives from a point until the stack is empty
fn run_stack() {
    var steps = 0u;
    loop {
        if (sp == 0u || steps >= 65536u) {
            break;
        }

        steps = steps + 1u;
        let f = stack[sp - 1u];
        if (f.kind == F_RULE) {
            if (f.b >= f.n) {
                sp = sp - 1u;
                continue;
            }

            stack[sp - 1u].b = f.b + 1u;
            let r = P(H_RULES) + f.a * 2u;
            run_node(P(r) + f.b, f.e, f.depth);
        } else if (f.kind == F_CLUSTER) {
            if (f.b >= f.n) {
                sp = sp - 1u;
                continue;
            }

            stack[sp - 1u].b = f.b + f.e.lanes;
            cluster_point(f.a, f.e, f.b, f.n, f.depth);
        } else {
            sp = sp - 1u;
            if (f.a == EMIT_NODE) {
                run_node(f.b, f.e, f.depth);
            } else if (f.a == EMIT_RULE && f.depth < DEPTH) {
                var g: Frame;
                g.kind = F_RULE;
                g.a = f.b;
                g.b = 0u;
                g.n = P(P(H_RULES) + f.b * 2u + 1u);
                g.depth = f.depth + 1u;
                g.e = f.e;
                push(g);
            }
        }
    }
}

// Position of the candidate of a lattice cell in fixed point
fn candidate(a: u32, seed: u32, ix: i32, iz: i32) -> vec2i {
    let lattice = bitcast<i32>(P(a));
    let jitter = P(a + 1u);
    let margin = bitcast<i32>(P(a + 2u));
    let hx = pcg_cell(seed, ix, iz, SALT_X).x;
    let hz = pcg_cell(seed, ix, iz, SALT_Z).x;
    return vec2i(ix * lattice + margin + i32(((hx >> 16u) * jitter) >> 16u),
        iz * lattice + margin + i32(((hz >> 16u) * jitter) >> 16u));
}

// Whether a candidate keeps its spacing to the candidates of a higher priority around it and
// the density keeps it
fn spaced(n: u32, seed: u32, ix: i32, iz: i32, p: vec2i) -> bool {
    let a = n + N_ARGS;
    if ((P(n + N_FLAGS) & FLAG_POISSON) != 0u) {
        let own = pcg_cell(seed, ix, iz, SALT_PRIORITY);
        let d2 = PF(a + 4u);
        for (var dz = -2; dz <= 2; dz++) {
            for (var dx = -2; dx <= 2; dx++) {
                if (dx == 0 && dz == 0) {
                    continue;
                }

                let other = pcg_cell(seed, ix + dx, iz + dz, SALT_PRIORITY);
                var up = other.y > own.y || (other.y == own.y && other.x > own.x);
                if (all(other == own)) {
                    up = dz > 0 || (dz == 0 && dx > 0);
                }

                if (!up) {
                    continue;
                }

                let d = vec2f(candidate(a, seed, ix + dx, iz + dz) - p);
                if (dot(d, d) < d2) {
                    return false;
                }
            }
        }
    }

    let keep = PF(a + 3u);
    return keep >= 1.0 || pcg_unit(pcg_cell(seed, ix, iz, SALT_KEEP)) < keep;
}

// Run the candidate of a lattice cell of a root scatter
fn walk(t: u32, pass_mode: u32) {
    var lo = 0u;
    var hi = pass_.count;
    loop {
        if (hi - lo <= 1u) {
            break;
        }

        let mid = (lo + hi) / 2u;
        if (inputs[pass_.first + mid * WORK_WORDS + 6u] <= t) {
            lo = mid;
        } else {
            hi = mid;
        }
    }

    let w = pass_.first + lo * WORK_WORDS;
    let lanes = inputs[w + 19u];
    let thread = t - inputs[w + 6u];
    let local = thread / lanes;
    let lane = thread % lanes;
    let nx = inputs[w + 4u];
    job_load(inputs[w], pass_mode);
    let node = inputs[w + 1u];
    let ix = bitcast<i32>(inputs[w + 2u]) + i32(local % nx);
    let iz = bitcast<i32>(inputs[w + 3u]) + i32(local / nx);
    let counts = inputs[w + 7u] != 0u;
    let n = node_at(node);
    let a = n + N_ARGS;
    var seed = P(a + 5u);
    if (inputs[w + 8u] != 0u) {
        if (!gate_keeps(inputs[w + 10u])) {
            return;
        }

        region = w;
        seed = inputs[w + 9u];
    }

    let fixed = candidate(a, seed, ix, iz);
    let p = vec2f(fixed) / FIXED;
    if (region_distance(p) >= 0.0) {
        return;
    }

    let owned = counts && lane == 0u && within(p, core, 0.0);
    if (owned) {
        count_add(C_CANDIDATES, 1u);
    }

    if (!spaced(n, seed, ix, iz, fixed)) {
        if (owned) {
            count_add(C_THINNED, 1u);
        }

        return;
    }

    var e: Elem;
    e.lane = lane;
    e.lanes = lanes;
    e.id = pcg_hash(pcg_cell(seed, ix, iz, SALT_ID), P(a), 0u);
    e.p = p;
    e.cell = 1u;
    e.seed = seed;
    e.ix = ix;
    e.iz = iz;
    if (!when_keep(n, &e)) {
        if (owned) {
            count_add(C_FILTERED, 1u);
        }

        return;
    }

    sp = 0u;
    push_emit(P(n + N_EMIT_KIND), P(n + N_EMIT), e, 1u);
    run_stack();
}

// Empty the lists and the counters of the jobs
fn prepare(t: u32) {
    if (t < pass_.jobs * HEAD_WORDS) {
        atomicStore(&heads[t], NONE);
    }

    if (t < pass_.jobs * COUNTER_WORDS) {
        let j = t / COUNTER_WORDS;
        let base = inputs[pass_.table + j * JOB_WORDS + 10u];
        atomicStore(&out[base + t % COUNTER_WORDS], 0u);
    }
}

// Whether the gate of an anchor keeps what it holds, an anchor plus one, 0 for none
fn gate_keeps(anchor: u32) -> bool {
    return anchor == 0u || gates[anchor - 1u].y > 0.5;
}

// Link an object of a coarser tile or placed by hand into the import list of its job
fn import_entry(t: u32) {
    let s = pass_.first + t * ENTRY_WORDS;
    job_load(inputs[s + 9u], 1u);
    if (!gate_keeps(inputs[s + 4u])) {
        return;
    }

    let idx = atomicAdd(&out[rbase + C_ENTRIES], 1u);
    if (idx >= ecap) {
        count_add(C_OVERFLOW, 1u);
        return;
    }

    let i = ebase + idx;
    for (var k = 0u; k < 9u; k++) {
        entries[i * ENTRY_WORDS + k] = inputs[s + k];
    }

    entries[i * ENTRY_WORDS + 4u] = 0u;

    let p = vec2f(bitcast<f32>(inputs[s]), bitcast<f32>(inputs[s + 1u]));
    let c = cell_of(p);
    entries[i * ENTRY_WORDS + 9u] =
        atomicExchange(&heads[hbase + (LIST_IMPORT * GRID + c.y) * GRID + c.x], i);
}

// Height of the ground at a point of the frame of the terrain, else a fallback where it has none
fn ground_or(p: vec2f, fallback: f32) -> f32 {
    let tile = sample_at(p);
    if (!tile.found) {
        return fallback;
    }

    return surface_height(p, tile);
}

// Whether the condition of the node of a fixed point keeps it, 0 for none, by the random value
// the layout drew for it
fn fixed_keeps(cond: u32, r: f32, p: vec2f) -> bool {
    if (cond == 0u) {
        return true;
    }

    var e: Elem;
    e.p = p;
    let w = when_weight(node_at(cond - 1u), e);
    return w >= 1.0 || (w > 0.0 && r < w);
}

// Ground an instance the layout placed on a region of the tile of its job, where its gates and
// its condition keep it: on the ground under it, level at the highest ground under its length
// when stepped, with the depth to the lowest as the height of a skirt, rolled with the ground at
// the ends of its length
fn fixed_place(t: u32) {
    let s = pass_.first + t * FIXED_WORDS;
    job_load(inputs[s + 11u], 4u);
    if (!gate_keeps(inputs[s + 10u])) {
        return;
    }

    let p = vec2f(bitcast<f32>(inputs[s]), bitcast<f32>(inputs[s + 1u]));
    let tile = sample_at(p);
    if (!tile.found) {
        if (!outside(p)) {
            count_add(C_MISSING, 1u);
        }

        return;
    }

    if (!fixed_keeps(inputs[s + 16u], bitcast<f32>(inputs[s + 17u]), p)) {
        return;
    }

    let flags = inputs[s + 13u];
    let half = bitcast<f32>(inputs[s + 14u]);
    let heading = bitcast<f32>(inputs[s + 15u]);
    let dir = vec2f(cos(heading), sin(heading));
    let above = bitcast<f32>(inputs[s + 2u]);
    let g = surface_height(p, tile);
    var y = g + above;
    var scale = inputs[s + 6u];
    var roll = 0.0;
    if ((flags & GROUND_STEPPED) != 0u) {
        var lo = g;
        var hi = g;
        for (var k = 0u; k <= 4u; k++) {
            let h = ground_or(p + dir * half * (f32(k) * 0.5 - 1.0), g);
            lo = min(lo, h);
            hi = max(hi, h);
        }

        y = hi + above;
        if ((flags & GROUND_SKIRT) != 0u) {
            let depth = hi - lo - above;
            if (depth <= 0.01) {
                return;
            }

            scale = bitcast<u32>(depth);
        }
    }

    if ((flags & GROUND_ROLL) != 0u) {
        let ga = ground_or(p - dir * half, g);
        let gb = ground_or(p + dir * half, g);
        roll = atan2(gb - ga, max(half * 2.0, 1e-6));
        if ((flags & GROUND_FLIP) != 0u) {
            roll = -roll;
        }
    }

    let slot = atomicAdd(&out[rbase + C_RECORDS], 1u);
    if (slot >= rcap) {
        count_add(C_OVERFLOW, 1u);
        return;
    }

    let o = rbase + COUNTER_WORDS + slot * RECORD_WORDS;
    atomicStore(&out[o], bitcast<u32>(p.x));
    atomicStore(&out[o + 1u], bitcast<u32>(y));
    atomicStore(&out[o + 2u], bitcast<u32>(p.y));
    for (var k = 3u; k < 10u; k++) {
        atomicStore(&out[o + k], inputs[s + k]);
    }

    atomicStore(&out[o + 6u], scale);
    if ((flags & GROUND_ROLL) != 0u) {
        atomicStore(&out[o + 5u], bitcast<u32>(roll));
    }

    let align = clamp(bitcast<f32>(inputs[s + 12u]), 0.0, 1.0);
    if (align > 0.0) {
        let yaw = bitcast<f32>(inputs[s + 4u]);
        var nrm = vec3f(0.0, 1.0, 0.0);
        let m = mix(nrm, ground_normal(tile), align);
        if (length(m) > 1e-6) {
            nrm = normalize(m);
        }

        let cy = cos(yaw);
        let sy = sin(yaw);
        let nx = clamp(nrm.x * cy - nrm.z * sy, -1.0, 1.0);
        let nz = nrm.x * sy + nrm.z * cy;
        atomicStore(&out[o + 3u], bitcast<u32>(atan2(nz, nrm.y)));
        atomicStore(&out[o + 5u], bitcast<u32>(asin(-nx)));
    }
}

@compute @workgroup_size(64)
fn cs_prepare(@builtin(global_invocation_id) gid: vec3u) {
    let t = gid.x + gid.y * pass_.wide;
    if (t < pass_.threads) {
        prepare(t);
    }
}

@compute @workgroup_size(64)
fn cs_import(@builtin(global_invocation_id) gid: vec3u) {
    let t = gid.x + gid.y * pass_.wide;
    if (t < pass_.threads) {
        import_entry(t);
    }
}

@compute @workgroup_size(64)
fn cs_fixed(@builtin(global_invocation_id) gid: vec3u) {
    let t = gid.x + gid.y * pass_.wide;
    if (t < pass_.threads) {
        fixed_place(t);
    }
}

@compute @workgroup_size(64)
fn cs_pre(@builtin(global_invocation_id) gid: vec3u) {
    let t = gid.x + gid.y * pass_.wide;
    if (t < pass_.threads) {
        walk(t, 2u);
    }
}

@compute @workgroup_size(64)
fn cs_walk(@builtin(global_invocation_id) gid: vec3u) {
    let t = gid.x + gid.y * pass_.wide;
    if (t < pass_.threads) {
        walk(t, 3u);
    }
}
