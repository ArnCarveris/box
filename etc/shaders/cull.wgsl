// Cull pass: tests the instances of the draws of a cull group, a view and the cascades of its
// shadows, against the frustum of each, its smallest projected size and, for a view, the depth
// pyramid of the geometry it drew first, and writes the slots of the instances to draw,
// compacted per draw, with the instance count of its indexed indirect draw arguments.

#include "include/instance.wgsl"
#include "include/draw_range.wgsl"
#include "include/cull_instance.wgsl"
#include "include/surface_data.wgsl"
#include "include/hiz_test.wgsl"
#include "include/receivers.wgsl"

struct Cull {
    jobs: vec4u,
    view_proj: mat4x4f,
    hiz: vec4u,
    scan: vec4u,
    // World position of the camera that picks the levels of detail and that the draw ranges
    // are measured from, w 1; w 0 culls no instance by its range.
    camera: vec4f,
    // x: the half width of the crossfade around the distance of a level as a share of it, 0 for
    // none; y to w: the distance at which level i starts, for levels 1 to 3.
    lod: vec4f,
    // The render origin as box_gpu_origin_split packs it (render_origin.wgsl)
    origin: vec4i,
    projection: vec4f,
};

struct Frustum {
    planes: array<vec4f, 6>,
    clip_w: vec4f,
    size: vec4f,
    // x: first word of the counters of its view in args (drawn, frustum culled, range culled),
    // y: its flags, z: first word of its receiver mask in receivers plus one, 0 for none, w: the
    // first vec4 of its portal visibility block in portals, 0 for none.
    flags: vec4u,
    // World position of the light of a shadow tile, w 1, w 0 for a frustum without a light.
    light: vec4f,
    // Rows of the light space x and y of a cascade with a receiver mask, from -1 to 1 over it.
    axes: array<vec4f, 2>,
};

struct Job {
    first: u32,
    count: u32,
    args: u32,
    base: u32,
    center: vec3f,
    history: u32,
    extent: vec3f,
    list: u32,
    mask: u32,
    // 1 for a batch of LightFixture shapes: a frustum with a light inside the world box of an
    // instance does not draw it.
    fixture: u32,
    // Page slot plus one of the instance no frustum of the group draws, the shape of a planar
    // reflection, 0 for none.
    exclude: u32,
    // A batch with a WindSway (MeshShader.wind): the bits of the world distance its vertices move
    // at most, which the world box of each instance grows by; 0 for the other batches. The level
    // jobs of cull_lod use it otherwise.
    reach: u32,
    // DrawRange near, far and fade of the batch, 0 for none (draw_range.wgsl); w the owner code
    // of its instances (box_portal_owner_code), 0 for instances every portal block sees. In a
    // job of cull_lod w is the levels it adds to the level of an instance, without a crossfade,
    // 1 for the casters of a shadow, whose texels do not resolve the finer level.
    range: vec4f,
    // 1 for a batch whose bounds hold the local bounds of the parametric surfaces of its
    // instances: an instance with a surface is tested with its own bounds (p[22] and p[23] of
    // its surface), the others with those of the job.
    surfaces: u32,
    // Distance a job of cull_lod picks the level of every instance at, the static casters of a
    // cascade; 0 for the distance of the instance to the camera.
    lod: f32,
    view_height: f32,
    range_limit: f32,
};

// Words of the arguments of a draw: its indexed indirect draw arguments, the instance count the
// second and baseVertex the fourth, then the surface asset base of its mesh and the owner code
// of its batch (BOX_GPU_DRAW_ARGS).
const ARGS: u32 = 7u;

// A visible entry of a draw, the vertex stream of its instances: the slot of an instance with the
// surface asset base and baseVertex of the mesh of the draw and the owner code of its batch
// (box_gpu_visible_t).
struct Visible {
    slot: u32,
    asset_base: u32,
    base_vertex: u32,
    owner: u32,
};

// Job without history: a blended draw, or a draw of a view without occlusion.
const NONE: u32 = 0xffffffffu;

// Phases in jobs.z: one phase without occlusion, the early and the late phase with it.
const PHASE_ALL: u32 = 0u;
const PHASE_EARLY: u32 = 1u;
const PHASE_LATE: u32 = 2u;

// Words of the mask a caster reads at most; a caster that covers more is kept.
const RECEIVER_READS: u32 = 64u;

// Frustums of a cull group at most, one bit each of a job's mask.
const GROUP_VIEWS: u32 = 32u;

// Levels of detail at most, BOX_LOD_LEVELS_MAX.
const LOD_LEVELS: u32 = 4u;

// Flag of a frustum (flags.y) with an occlusion history: it runs the phase of the dispatch,
// the other frustums run one phase.
const FRUSTUM_HISTORY: u32 = 4u;

// Words of a table entry: job, first scan word, workgroups, draw arguments, first visible entry,
// first word of its counters in args, then for a late entry with a history its early draw
// arguments plus one and first early visible entry, which it appends what it keeps to, else two
// zeros.
const ENTRY_WORDS: u32 = 8u;

// Words of a workgroup of the cull_instances list: job, first scan word of the job, first table
// entry of the job, the workgroup in the job.
const LIST_WORDS: u32 = 4u;

@group(0) @binding(0) var<uniform> cull: Cull;
@group(0) @binding(1) var<storage, read> jobs: array<Job>;
@group(0) @binding(2) var<storage, read_write> visible_slots: array<Visible>;
@group(0) @binding(3) var<storage, read_write> args: array<atomic<u32>>;
@group(0) @binding(4) var receivers: texture_2d<u32>;
@group(0) @binding(5) var<storage, read> slot_lists: array<u32>;
@group(0) @binding(6) var<storage, read_write> scan_words: array<u32>;
@group(0) @binding(7) var<uniform> frustums: array<Frustum, 32>;
@group(0) @binding(14) var<uniform> portals: array<vec4f, 2048>;
@group(1) @binding(0) var<storage, read> transforms: array<InstanceTransform>;
@group(1) @binding(3) var<storage, read> surfaces: array<SurfaceData>;
@group(2) @binding(0) var<storage, read_write> history: array<u32>;
@group(2) @binding(1) var pyramid: texture_2d<f32>;

@group(0) @binding(8) var hiz_depth: texture_depth_2d;
@group(0) @binding(9) var hiz_src: texture_2d<f32>;
@group(0) @binding(10) var hiz_dst: texture_storage_2d<r32float, write>;
@group(0) @binding(11) var hiz_dst1: texture_storage_2d<r32float, write>;
@group(0) @binding(12) var hiz_dst2: texture_storage_2d<r32float, write>;
@group(0) @binding(13) var hiz_dst3: texture_storage_2d<r32float, write>;
@group(0) @binding(14) var hiz_sampler: sampler;

// Scan words per workgroup and frustum of a parallel dispatch: two mask words and the count,
// which cull_scan replaces with the offset of the workgroup.
const SCAN_WORDS: u32 = 3u;

var<workgroup> group_masks: array<atomic<u32>, 64>;
var<workgroup> group_culled: array<atomic<u32>, 32>;
var<workgroup> group_ranged: array<atomic<u32>, 32>;
var<workgroup> scan_sums: array<u32, 256>;
var<workgroup> hiz_tile: array<f32, 64>;

// The local bounds an instance of a job is tested with: those of its surface for a job with
// surfaces and an instance with one, else those of the job.
fn local_bounds(job: Job, slot: u32) -> InstanceBox {
    var result = InstanceBox(job.center, job.extent);
    if (job.surfaces != 0u && surfaces[slot].p[0].x != 0.0) {
        result = InstanceBox(surfaces[slot].p[22].xyz, surfaces[slot].p[23].xyz);
    }

    return result;
}

// The box around the local bounds of an instance moved into world space by its model matrix,
// grown by the reach of a swaying batch.
fn bounds(job: Job, own_box: InstanceBox, m: mat4x4f) -> InstanceBox {
    var result = instance_box(m, own_box.center, own_box.extent);
    if (job.reach != 0u) {
        result.extent += vec3f(bitcast<f32>(job.reach));
    }

    return result;
}

// Planes of an entry of a portal visibility block, BOX_PORTAL_BLOCK_PLANES.
const PORTAL_PLANES: u32 = 8u;

// Factor of the second sector in an owner code, BOX_PORTAL_OWNER_SECOND.
const PORTAL_OWNER_SECOND: u32 = 4096u;

// Whether one of a run of entries of a portal visibility block sees a box: slot holds the
// first vec4 of the entries, relative to the block, and their number, negative for a sector
// seen with the frustum of the camera.
fn portal_entries_see(b: InstanceBox, base: u32, slot: vec4f) -> bool {
    if (slot.y < 0.0) {
        return true;
    }

    let first = base + u32(slot.x);
    let count = u32(slot.y);
    for (var e = 0u; e < count; e++) {
        var inside = true;
        for (var i = 0u; i < PORTAL_PLANES; i++) {
            let p = portals[first + e * PORTAL_PLANES + i];
            if (dot(p.xyz, b.center) + p.w + dot(abs(p.xyz), b.extent) < 0.0) {
                inside = false;
            }
        }

        if (inside) {
            return true;
        }
    }

    return false;
}

// Whether the entries of one sector of a portal visibility block see a box: sector 0 is the
// outdoors, whose entries the header holds; a sector the block does not hold sees nothing.
fn portal_sector_sees(b: InstanceBox, base: u32, sector: u32) -> bool {
    let header = portals[base];
    if (sector == 0u) {
        return portal_entries_see(b, base, vec4f(header.z, header.w, 0.0, 0.0));
    }

    if (sector >= u32(header.x)) {
        return false;
    }

    return portal_entries_see(b, base, portals[base + sector]);
}

// Whether the portal traversal of the view of a frustum sees a world space box of an owner
// (box_portal_block_sees). The block holds a header (the sectors of the index, the number of
// entries, those of the outdoors), one vec4 per sector of the index at its index (its entries) and
// the planes of the entries, that of the portal last.
// The owner code holds the index plus one of the sector that owns the box,
// and for a box in a portal the index plus one of its other sector times PORTAL_OWNER_SECOND; the
// box is seen when an entry of one of them sees it. A code of 0 and a frustum without a block
// see every box.
fn portal_visible(b: InstanceBox, f: u32, owner: u32) -> bool {
    let base = frustums[f].flags.w;
    if (base == 0u || owner == 0u) {
        return true;
    }

    let first = owner % PORTAL_OWNER_SECOND;
    let second = owner / PORTAL_OWNER_SECOND;
    if (first != 0u && portal_sector_sees(b, base, first - 1u)) {
        return true;
    }

    return second != 0u && portal_sector_sees(b, base, second - 1u);
}

// Whether a world space box may cover an opening the view of a frustum sees through: it reaches into
// the hull of an entry on the near side of its portal. The marks of the portals are drawn after the
// early phase alone, so what the late phase drew before an opening would be missing in it.
// shortcut: a sector seen whole through too many openings to list holds none of them, list the
// openings apart from the sectors when that shows.
fn portal_covers(b: InstanceBox, f: u32) -> bool {
    let base = frustums[f].flags.w;
    if (base == 0u) {
        return false;
    }

    let first = base + u32(portals[base].x);
    let count = u32(portals[base].y);
    for (var e = 0u; e < count; e++) {
        let at = first + e * PORTAL_PLANES;
        let p = portals[at + PORTAL_PLANES - 1u];
        var inside = dot(p.xyz, b.center) + p.w - dot(abs(p.xyz), b.extent) < 0.0;
        for (var i = 0u; inside && i < PORTAL_PLANES - 1u; i++) {
            let h = portals[at + i];
            inside = dot(h.xyz, b.center) + h.w + dot(abs(h.xyz), b.extent) >= 0.0;
        }

        if (inside) {
            return true;
        }
    }

    return false;
}

// Whether a world space box reaches into a frustum of the group and is large enough there.
// The size is the diameter of the sphere around the box in pixels, tested only when the box is
// in front of the camera (w beyond the radius); size.z is 0 for orthographic projections and
// size.y 0 for a frustum that does not test it.
fn visible(b: InstanceBox, f: u32) -> bool {
    for (var i = 0u; i < 6u; i++) {
        let p = frustums[f].planes[i];
        if (dot(p.xyz, b.center) + p.w + dot(abs(p.xyz), b.extent) < 0.0) {
            return false;
        }
    }

    let size = frustums[f].size;
    if (size.y <= 0.0) {
        return true;
    }
    let radius = length(b.extent);
    let w = dot(frustums[f].clip_w, vec4f(b.center, 1.0));
    return w <= radius * size.z || 2.0 * radius * size.x >= size.y * w;
}

// Whether a world space box casts a shadow a frustum with a receiver mask needs: the light
// travels along the depth of its cascade, so the shadow of the box falls in the texels its x and
// y cover, and it is needed when one of them holds a surface the view drew. True for a frustum
// without a mask and for a box that covers more than RECEIVER_READS words.
fn receives(b: InstanceBox, f: u32) -> bool {
    let first = frustums[f].flags.z;
    if (first == 0u) {
        return true;
    }

    let ax = frustums[f].axes[0];
    let ay = frustums[f].axes[1];
    let c = vec2f(dot(ax.xyz, b.center) + ax.w, dot(ay.xyz, b.center) + ay.w);
    let e = vec2f(dot(abs(ax.xyz), b.extent), dot(abs(ay.xyz), b.extent));
    let t = vec4u(receiver_texels(c - e, c + e));
    let w0 = t.x / 32u;
    let w1 = t.z / 32u;
    if ((t.w - t.y + 1u) * (w1 - w0 + 1u) > RECEIVER_READS) {
        return true;
    }

    for (var y = t.y; y <= t.w; y++) {
        for (var w = w0; w <= w1; w++) {
            let word = first - 1u + y * RECEIVER_ROW + w;
            let mask = textureLoad(receivers,
                vec2u(word % RECEIVER_STRIDE, word / RECEIVER_STRIDE), 0).x;
            if ((mask & receiver_bits(w, t.x, t.z)) != 0u) {
                return true;
            }
        }
    }

    return false;
}

// Whether the box of an instance is behind the depth pyramid. The eight corners of the box
// give its screen rectangle and its nearest depth (the largest with reversed Z); the finest
// level whose texels are a third of the rectangle covers it with at most four by four texels,
// and the instance is hidden when its nearest depth is farther than the farthest depth they
// hold. A box that reaches behind the camera or in front of the near plane is never hidden.
fn occluded(job: Job, own_box: InstanceBox, m: mat4x4f) -> bool {
    let local_center = own_box.center;
    let local_extent = own_box.extent;
    var center = m[0].xyz * local_center.x + m[1].xyz * local_center.y + m[2].xyz * local_center.z +
        m[3].xyz;
    var ax = m[0].xyz * local_extent.x;
    var ay = m[1].xyz * local_extent.y;
    var az = m[2].xyz * local_extent.z;
    // A swaying instance tests the world box around its moved vertices.
    if (job.reach != 0u) {
        let b = bounds(job, own_box, m);
        center = b.center;
        ax = vec3f(b.extent.x, 0.0, 0.0);
        ay = vec3f(0.0, b.extent.y, 0.0);
        az = vec3f(0.0, 0.0, b.extent.z);
    }
    let origin = cull.view_proj * vec4f(center, 1.0);
    let dx = cull.view_proj * vec4f(ax, 0.0);
    let dy = cull.view_proj * vec4f(ay, 0.0);
    let dz = cull.view_proj * vec4f(az, 0.0);
    var lo = vec2f(1.0);
    var hi = vec2f(0.0);
    var depth = 0.0;
    var crossed = false;
    for (var i = 0u; i < 8u; i++) {
        let p = origin + select(-dx, dx, (i & 1u) != 0u) + select(-dy, dy, (i & 2u) != 0u) +
            select(-dz, dz, (i & 4u) != 0u);
        if (p.w <= 1e-6) {
            crossed = true;
        } else {
            let ndc = p.xyz / p.w;
            let uv = vec2f(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
            lo = min(lo, uv);
            hi = max(hi, uv);
            depth = max(depth, ndc.z);
        }
    }

    if (crossed) {
        return false;
    }

    return hiz_hidden(lo, hi, depth, cull.hiz);
}

// Thresholds of the draw range of a job for an instance seen from the camera of the group: its
// origin beyond far + fade or nearer than near - fade is hidden (range_hidden). Every pixel draws
// without a range or for a group without a camera (cull.camera.w 0).
fn range_at(job: Job, m: mat4x4f) -> vec2u {
    var result = vec2u(255u, 0u);
    if (cull.camera.w != 0.0 && range_set(job.range)) {
        var limits = job.range;
        if (job.view_height > 0.0) {
            if (cull.projection.y > 0.0) {
                let edge = job.view_height * cull.projection.y;
                if (job.range.y == 0.0) {
                    limits.z *= edge / limits.x;
                    limits.x = edge;
                } else {
                    limits.z *= edge / limits.y;
                    limits.y = edge;
                }
            } else if (cull.projection.x < job.view_height) {
                if (job.range.y == 0.0) {
                    return vec2u(0u);
                }
                limits.y = job.range_limit;
            }
            if (job.range_limit > 0.0) {
                limits.y = min(limits.y, job.range_limit);
            }
        }
        result = range_thresholds(limits, length(m[3].xyz - cull.camera.xyz));
    }
    return result;
}

// Visible slot of an instance: its slot with the dither code of its thresholds above it.
fn ranged_slot(slot: u32, t: vec2u) -> u32 {
    return slot | (range_code(t) << RANGE_SLOT_BITS);
}

// The visible entry of an instance slot drawn by the arguments of a draw.
fn visible_entry(slot: u32, draw: u32) -> Visible {
    return Visible(slot, atomicLoad(&args[draw * ARGS + 5u]),
        atomicLoad(&args[draw * ARGS + 3u]), atomicLoad(&args[draw * ARGS + 6u]));
}

// Whether the light of a frustum is inside a world space box, inclusive; false for a frustum
// without a light.
fn holds(b: InstanceBox, f: u32) -> bool {
    let light = frustums[f].light;
    return light.w != 0.0 && all(abs(light.xyz - b.center) <= b.extent);
}

// Phase a frustum of the group runs in: the phase of the dispatch for the frustum with a
// history, the only phase for the others.
fn phase_of(f: u32) -> u32 {
    return select(PHASE_ALL, cull.jobs.z, (frustums[f].flags.y & FRUSTUM_HISTORY) != 0u);
}

// Whether a frustum draws an instance in its phase, and whether it is outside the frustum. An
// instance out of its draw range (ranged) is never drawn, the callers count it as range culled.
// The early phase draws what the history holds visible and what may cover an opening, the late phase
// the rest; it writes the history of a job that has one.
fn decide(job: Job, slot: u32, m: mat4x4f, own_box: InstanceBox, b: InstanceBox, f: u32,
    ranged: bool) -> vec2<bool>
{
    let phase = phase_of(f);
    let inside = !ranged && slot + 1u != job.exclude && visible(b, f) &&
        portal_visible(b, f, u32(job.range.w)) && receives(b, f);
    var draw = inside;
    if (phase == PHASE_EARLY) {
        draw = inside && (job.history == NONE || history[job.history + slot] == 0u ||
            portal_covers(b, f));
    } else if (phase == PHASE_LATE) {
        let now = inside && !occluded(job, own_box, m);
        draw = now;
        if (job.history != NONE) {
            draw = now && history[job.history + slot] != 0u && !portal_covers(b, f);
            history[job.history + slot] = select(1u, 0u, now);
        }
    }

    return vec2<bool>(draw, !ranged && !inside);
}

@compute @workgroup_size(64)
fn cull_instances(
    @builtin(local_invocation_index) local: u32,
    @builtin(workgroup_id) group: vec3u,
    @builtin(num_workgroups) groups: vec3u)
{
    let g = group.y * groups.x + group.x;
    if (g >= cull.scan.w) {
        return;
    }

    let at = cull.scan.z + g * LIST_WORDS;
    let job = jobs[scan_words[at]];
    let scan = scan_words[at + 1u];
    let entry = scan_words[at + 2u];
    let part = scan_words[at + 3u];
    let job_groups = scan_words[entry + 2u];
    let index = part * 64u + local;
    let word = local / 32u;
    let bit = local % 32u;
    var own = 0u;
    var packed = 0u;
    atomicStore(&group_masks[local], 0u);
    if (local < GROUP_VIEWS) {
        atomicStore(&group_culled[local], 0u);
        atomicStore(&group_ranged[local], 0u);
    }

    workgroupBarrier();
    if (index < job.count) {
        let slot = listed_slot(job.first, job.list, index);
        let m = instance_model(transforms[slot], cull.origin);
        let own_box = local_bounds(job, slot);
        let b = bounds(job, own_box, m);
        var drawn = 0u;
        var culled = 0u;
        var ranged = 0u;
        var bits = job.mask;
        let fixture = job.fixture != 0u;
        let range = range_at(job, m);
        let hidden = range_hidden(range);
        while (bits != 0u) {
            let f = firstTrailingBit(bits);
            bits &= bits - 1u;
            var d = vec2<bool>(false, true);
            if (!fixture || !holds(b, f)) {
                d = decide(job, slot, m, own_box, b, f, hidden);
            }
            if (d.x) {
                drawn |= 1u << f;
            }

            if (phase_of(f) != PHASE_EARLY) {
                if (hidden) {
                    ranged |= 1u << f;
                } else if (d.y) {
                    culled |= 1u << f;
                }
            }
        }

        own = drawn;
        packed = ranged_slot(slot, range);
        while (drawn != 0u) {
            let f = firstTrailingBit(drawn);
            drawn &= drawn - 1u;
            atomicOr(&group_masks[f * 2u + word], 1u << bit);
        }

        while (culled != 0u) {
            let f = firstTrailingBit(culled);
            culled &= culled - 1u;
            atomicAdd(&group_culled[f], 1u);
        }

        while (ranged != 0u) {
            let f = firstTrailingBit(ranged);
            ranged &= ranged - 1u;
            atomicAdd(&group_ranged[f], 1u);
        }
    }

    workgroupBarrier();
    if (job_groups == 1u) {
        while (own != 0u) {
            let f = firstTrailingBit(own);
            own &= own - 1u;
            let k = countOneBits(job.mask & ((1u << f) - 1u));
            let low = atomicLoad(&group_masks[f * 2u]);
            let mask = select(atomicLoad(&group_masks[f * 2u + 1u]), low, local < 32u);
            let below = countOneBits(mask & ((1u << bit) - 1u)) +
                select(countOneBits(low), 0u, local < 32u);
            let e = entry + k * ENTRY_WORDS;
            let visible = visible_entry(packed, scan_words[e + 3u]);
            visible_slots[scan_words[e + 4u] + below] = visible;
            let early = scan_words[e + 6u];
            if (early != 0u) {
                let kept = atomicLoad(&args[(early - 1u) * ARGS + 1u]);
                visible_slots[scan_words[e + 7u] + kept + below] = visible;
            }
        }
    }

    storageBarrier();
    if (local < GROUP_VIEWS && ((job.mask >> local) & 1u) != 0u) {
        let k = countOneBits(job.mask & ((1u << local) - 1u));
        let low = atomicLoad(&group_masks[local * 2u]);
        let high = atomicLoad(&group_masks[local * 2u + 1u]);
        let total = countOneBits(low) + countOneBits(high);
        if (job_groups == 1u) {
            let e = entry + k * ENTRY_WORDS;
            atomicStore(&args[scan_words[e + 3u] * ARGS + 1u], total);
            if (total > 0u) {
                atomicAdd(&args[scan_words[e + 5u]], total);
                mark_seen(scan_words[e + 3u]);
            }

            let early = scan_words[e + 6u];
            if (early != 0u && total > 0u) {
                atomicAdd(&args[(early - 1u) * ARGS + 1u], total);
            }
        } else {
            let words = scan + (k * job_groups + part) * SCAN_WORDS;
            scan_words[words] = low;
            scan_words[words + 1u] = high;
            scan_words[words + 2u] = total;
        }

        let culled = atomicLoad(&group_culled[local]);
        if (culled > 0u) {
            atomicAdd(&args[frustums[local].flags.x + 1u], culled);
        }

        let ranged = atomicLoad(&group_ranged[local]);
        if (ranged > 0u) {
            atomicAdd(&args[frustums[local].flags.x + 2u], ranged);
        }
    }
}

// Sets the bit of the draw arguments of a draw that kept an instance, in the words from
// cull.jobs.w on in a group with a history, which the read back of its draws reads; 0 for none.
fn mark_seen(draw: u32) {
    if (cull.jobs.w != 0u) {
        atomicOr(&args[cull.jobs.w + draw / 32u], 1u << (draw % 32u));
    }
}

// Exclusive offsets of the workgroups of the (job, frustum) entries of a table and their
// instance counts. A workgroup per entry (scan.y of them); its table entry at scan.x holds the
// first scan word and the workgroups of the entry, its draw arguments and its counters. Each
// invocation sums a contiguous run of the workgroup counts, the workgroup scans the 256 sums,
// and each invocation writes the offsets of its run.
@compute @workgroup_size(256)
fn cull_scan(
    @builtin(local_invocation_index) local: u32,
    @builtin(workgroup_id) group: vec3u,
    @builtin(num_workgroups) groups: vec3u)
{
    let e = group.y * groups.x + group.x;
    if (e >= cull.scan.y) {
        return;
    }

    let entry = cull.scan.x + e * ENTRY_WORDS;
    let base = scan_words[entry + 1u];
    let work = scan_words[entry + 2u];
    let per = (work + 255u) / 256u;
    let first = min(local * per, work);
    let last = min(first + per, work);
    var own = 0u;
    for (var g = first; g < last; g++) {
        own += scan_words[base + g * SCAN_WORDS + 2u];
    }

    scan_sums[local] = own;
    workgroupBarrier();
    for (var step = 1u; step < 256u; step *= 2u) {
        var add = 0u;
        if (local >= step) {
            add = scan_sums[local - step];
        }

        workgroupBarrier();
        scan_sums[local] += add;
        workgroupBarrier();
    }

    var offset = scan_sums[local] - own;
    for (var g = first; g < last; g++) {
        let count = scan_words[base + g * SCAN_WORDS + 2u];
        scan_words[base + g * SCAN_WORDS + 2u] = offset;
        offset += count;
    }

    if (local == 255u) {
        let total = scan_sums[255];
        atomicStore(&args[scan_words[entry + 3u] * ARGS + 1u], total);
        atomicAdd(&args[scan_words[entry + 5u]], total);
        if (total > 0u) {
            mark_seen(scan_words[entry + 3u]);
        }

        let early = scan_words[entry + 6u];
        if (early != 0u && total > 0u) {
            atomicAdd(&args[(early - 1u) * ARGS + 1u], total);
        }
    }
}

// Writes the drawn slots of the jobs of more than one workgroup of a table at their offsets, in
// slot order: a workgroup per workgroup of those jobs, which the table lists after the
// cull_instances list (scan.z, scan.w of them), over each frustum of its job.
@compute @workgroup_size(64)
fn cull_write(
    @builtin(local_invocation_index) local: u32,
    @builtin(workgroup_id) group: vec3u,
    @builtin(num_workgroups) groups: vec3u)
{
    let g = group.y * groups.x + group.x;
    if (g >= cull.scan.w) {
        return;
    }

    let at = cull.scan.z + g * LIST_WORDS;
    let entry = scan_words[at + 2u];
    let job_groups = scan_words[entry + 2u];
    let job = jobs[scan_words[at]];
    let part = scan_words[at + 3u];
    let index = part * 64u + local;
    if (index >= job.count) {
        return;
    }

    let scan = scan_words[at + 1u];
    let bit = local % 32u;
    let frustums = countOneBits(job.mask);
    let slot = listed_slot(job.first, job.list, index);
    let model = instance_model(transforms[slot], cull.origin);
    let packed = ranged_slot(slot, range_at(job, model));
    for (var k = 0u; k < frustums; k++) {
        let words = scan + (k * job_groups + part) * SCAN_WORDS;
        let low = scan_words[words];
        let mask = select(scan_words[words + 1u], low, local < 32u);
        if (((mask >> bit) & 1u) != 0u) {
            let below = countOneBits(mask & ((1u << bit) - 1u)) +
                select(countOneBits(low), 0u, local < 32u);
            let e = entry + k * ENTRY_WORDS;
            let offset = scan_words[words + 2u] + below;
            let visible = visible_entry(packed, scan_words[e + 3u]);
            visible_slots[scan_words[e + 4u] + offset] = visible;
            let early = scan_words[e + 6u];
            if (early != 0u) {
                let kept = atomicLoad(&args[(early - 1u) * ARGS + 1u]) -
                    atomicLoad(&args[scan_words[e + 3u] * ARGS + 1u]);
                visible_slots[scan_words[e + 7u] + kept + offset] = visible;
            }
        }
    }
}

@compute @workgroup_size(64)
fn cull_ordered(
    @builtin(local_invocation_index) local: u32,
    @builtin(workgroup_id) group: vec3u,
    @builtin(num_workgroups) groups: vec3u)
{
    let j = group.y * groups.x + group.x;
    if (j >= cull.jobs.y) {
        return;
    }

    let job = jobs[cull.jobs.x + j];
    let f = cull.jobs.w;
    let bit = local % 32u;
    var count = 0u;
    if (local == 0u) {
        atomicStore(&group_culled[0], 0u);
        atomicStore(&group_ranged[0], 0u);
    }

    for (var at = 0u; at < job.count; at += 64u) {
        atomicStore(&group_masks[local], 0u);
        workgroupBarrier();
        let i = at + local;
        var slot = 0u;
        var packed = 0u;
        var draw = false;
        if (i < job.count) {
            slot = listed_slot(job.first, job.list, i);

            let m = instance_model(transforms[slot], cull.origin);
            let range = range_at(job, m);
            let hidden = range_hidden(range);
            let own_box = local_bounds(job, slot);
            let d = decide(job, slot, m, own_box, bounds(job, own_box, m), f, hidden);
            draw = d.x;
            packed = ranged_slot(slot, range);
            if (draw) {
                atomicOr(&group_masks[local / 32u], 1u << bit);
            }

            if (hidden) {
                atomicAdd(&group_ranged[0], 1u);
            } else if (d.y) {
                atomicAdd(&group_culled[0], 1u);
            }
        }

        workgroupBarrier();
        let low = atomicLoad(&group_masks[0]);
        let high = atomicLoad(&group_masks[1]);
        if (draw) {
            let mask = select(high, low, local < 32u);
            let below = countOneBits(mask & ((1u << bit) - 1u)) +
                select(countOneBits(low), 0u, local < 32u);
            visible_slots[job.base + count + below] = visible_entry(packed, job.args);
        }

        count += countOneBits(low) + countOneBits(high);
        workgroupBarrier();
    }

    if (local == 0u) {
        let counter = frustums[f].flags.x;
        atomicStore(&args[job.args * ARGS + 1u], count);
        atomicAdd(&args[counter], count);
        atomicAdd(&args[counter + 1u], atomicLoad(&group_culled[0]));
        atomicAdd(&args[counter + 2u], atomicLoad(&group_ranged[0]));
    }
}

// Append an instance to the run of a level of a lod job, with the dither code of the crossfade
// between levels above its slot.
fn lod_append(job: Job, level: u32, slot: u32) {
    let at = atomicAdd(&args[(job.list + level) * ARGS + 1u], 1u);
    let visible = visible_entry(slot, job.list + level);
    visible_slots[job.base + level * job.history + at] = visible;
    if (job.fixture != 0u) {
        let merged = atomicAdd(&args[(job.fixture - 1u + level) * ARGS + 1u], 1u);
        if (job.exclude != 0u) {
            visible_slots[job.exclude - 1u + level * job.reach + merged] = visible;
        }
    }
}

// Sorts the instances a draw of a cull view kept in a phase into the runs of its levels of
// detail, a job (jobs.y of them from jobs.x) per row of workgroups that stride over its
// instances. The level of an instance is the last whose distance (lod) its bounding sphere is
// at from the camera, measured to the nearest point of the sphere, so a camera inside it keeps
// level 0. Within the crossfade (cull.lod.x) of the distance of a level an instance of a job
// with a range, whose passes dither, and that its range does not already dither goes to both
// levels around it, faded out of the one and into the other with complementary dither codes.
// The job reads its fields as:
//   first, count, args: first visible entry, instances at most and arguments of the draw
//   base, history, list: first entry of the level runs, entries of a run, first level arguments
//   mask: levels; center, extent: bounds of the mesh; range: DrawRange, w the level bias
//   fixture: first merged arguments plus one, counted with the level arguments, 0 for none
//   exclude, pad: for a late job the first entry of the early runs plus one and their entries,
//   which it appends to at the merged count, 0 for none
// The order of the instances in a run does not matter, as only opaque draws have levels.
@compute @workgroup_size(64)
fn cull_lod(
    @builtin(local_invocation_index) local: u32,
    @builtin(workgroup_id) group: vec3u,
    @builtin(num_workgroups) groups: vec3u)
{
    if (group.y >= cull.jobs.y) {
        return;
    }

    let job = jobs[cull.jobs.x + group.y];
    let total = min(atomicLoad(&args[job.args * ARGS + 1u]), job.count);
    let levels = min(job.mask, LOD_LEVELS);
    let bias = u32(job.range.w);
    let fade = select(0.0, cull.lod.x, range_set(job.range) && bias == 0u);
    for (var i = group.x * 64u + local; i < total; i += groups.x * 64u) {
        let slot = visible_slots[job.first + i].slot;
        let m = instance_model(transforms[slot_of(slot)], cull.origin);
        let center = (m * vec4f(job.center, 1.0)).xyz;
        let scale = max(max(length(m[0].xyz), length(m[1].xyz)), length(m[2].xyz));
        let radius = length(job.extent) * scale;
        var distance = max(length(center - cull.camera.xyz) - radius, 0.0);
        var level = 0u;
        if (cull.projection.z > 0.0) {
            var pixels = job.lod;
            if (pixels == 0.0) {
                pixels = cull.projection.z;
                if (cull.projection.y > 0.0) {
                    let depth = (cull.view_proj * vec4f(center, 1.0)).w;
                    pixels /= max(depth - radius, 0.001);
                }
            }
            var limit = job.view_height;
            for (var l = 1u; l < levels; l++) {
                if (radius * pixels <= limit) {
                    level = l;
                }
                limit *= 0.5;
            }
        } else {
            if (job.lod > 0.0) {
                distance = job.lod;
            }
            for (var l = 1u; l < levels; l++) {
                if (distance >= cull.lod[l]) {
                    level = l;
                }
            }
        }

        level = min(level + bias, levels - 1u);

        var edge = 0u;
        if (fade > 0.0 && range_of(slot) == 0u) {
            if (level + 1u < levels && distance > cull.lod[level + 1u] * (1.0 - fade)) {
                edge = level + 1u;
            } else if (level > 0u && distance < cull.lod[level] * (1.0 + fade)) {
                edge = level;
            }
        }

        if (edge == 0u) {
            lod_append(job, level, slot);
        } else {
            let at = cull.lod[edge];
            let t = u32(round(range_share(distance, at, at * fade) * 255.0));
            if (t < 255u) {
                lod_append(job, edge - 1u,
                    slot | (range_code(vec2u(255u, t)) << RANGE_SLOT_BITS));
            }
            if (t > 0u) {
                lod_append(job, edge, slot | (range_code(vec2u(t, 0u)) << RANGE_SLOT_BITS));
            }
        }
    }
}

// Appends the instances a run of a draw kept to the run of its pool, a job (jobs.y of them from
// jobs.x) per row of workgroups that stride over its instances, whose entries hold the header of
// the mesh of the run in place of its asset base and the asset base in place of its base vertex
// (pool_vertex.wgsl). The job reads its fields as:
//   first, count, args: first visible entry, entries at most and arguments of the run
//   base, list: first visible entry and arguments of the pool; mask: the header of the mesh
@compute @workgroup_size(64)
fn cull_pool(
    @builtin(local_invocation_index) local: u32,
    @builtin(workgroup_id) group: vec3u,
    @builtin(num_workgroups) groups: vec3u)
{
    if (group.y >= cull.jobs.y) {
        return;
    }

    let job = jobs[cull.jobs.x + group.y];
    let total = min(atomicLoad(&args[job.args * ARGS + 1u]), job.count);
    for (var i = group.x * 64u + local; i < total; i += groups.x * 64u) {
        let at = atomicAdd(&args[job.list * ARGS + 1u], 1u);
        let entry = visible_slots[job.first + i];
        visible_slots[job.base + at] = Visible(entry.slot, job.mask, entry.asset_base,
            entry.owner);
    }
}

fn hiz_next(local: vec2u, n: u32, below: vec2u) -> f32 {
    let inside = all(local < vec2u(n));
    var result = 1.0;
    if (inside) {
        let last = min(below, vec2u(n * 2u)) - 1u;
        let a = min(local * 2u, last);
        let b = min(local * 2u + 1u, last);
        result = min(min(hiz_tile[a.y * 8u + a.x], hiz_tile[a.y * 8u + b.x]),
            min(hiz_tile[b.y * 8u + a.x], hiz_tile[b.y * 8u + b.x]));
    }

    workgroupBarrier();
    if (inside) {
        hiz_tile[local.y * 8u + local.x] = result;
    }

    workgroupBarrier();
    return result;
}

fn hiz_rest(local: vec2u, group: vec2u, size: vec2u) {
    workgroupBarrier();
    let one = hiz_next(local, 4u, size);
    let at_one = group * 4u + local;
    if (all(local < vec2u(4u)) && all(at_one < textureDimensions(hiz_dst1))) {
        textureStore(hiz_dst1, at_one, vec4f(one, 0.0, 0.0, 0.0));
    }

    let two = hiz_next(local, 2u, textureDimensions(hiz_dst1));
    let at_two = group * 2u + local;
    if (all(local < vec2u(2u)) && all(at_two < textureDimensions(hiz_dst2))) {
        textureStore(hiz_dst2, at_two, vec4f(two, 0.0, 0.0, 0.0));
    }

    let three = hiz_next(local, 1u, textureDimensions(hiz_dst2));
    if (all(local == vec2u(0u)) && all(group < textureDimensions(hiz_dst3))) {
        textureStore(hiz_dst3, group, vec4f(three, 0.0, 0.0, 0.0));
    }
}

// Farthest depth of the depth pixels from lo up to hi, at most three by three: the minimum of
// the gathers of the first and the last two by two pixels, which overlap for three. An axis of
// one pixel, where the depth is as large as the first level, drops the second column or row.
fn hiz_gather(lo: vec2u, hi: vec2u) -> f32 {
    let depth = vec2f(textureDimensions(hiz_depth));
    let last = max(hi, lo + 2u) - 2u;
    let g = min(
        min(textureGather(hiz_depth, hiz_sampler, (vec2f(lo) + 1.0) / depth),
            textureGather(hiz_depth, hiz_sampler, (vec2f(vec2u(last.x, lo.y)) + 1.0) / depth)),
        min(textureGather(hiz_depth, hiz_sampler, (vec2f(vec2u(lo.x, last.y)) + 1.0) / depth),
            textureGather(hiz_depth, hiz_sampler, (vec2f(last) + 1.0) / depth)));
    let wide = hi > lo + 1u;
    return min(min(g.w, select(1.0, g.z, wide.x)),
        min(select(1.0, g.x, wide.y), select(1.0, g.y, all(wide))));
}

// First four levels of the pyramid from the depth of the early phase, two by two texels of the
// first level per invocation. The first level has a power of two size no larger than the depth,
// so a texel covers up to three by three depth pixels: every pixel its area touches.
@compute @workgroup_size(8, 8)
fn hiz_first(
    @builtin(local_invocation_id) local: vec3u,
    @builtin(workgroup_id) group: vec3u)
{
    let size = textureDimensions(hiz_dst);
    let depth = textureDimensions(hiz_depth);
    let id = group.xy * 8u + local.xy;
    let at = id * 2u;
    var texels = vec4f(1.0);
    if (all(at < size)) {
        let shift = countTrailingZeros(size);
        let lo = (at * depth) >> shift;
        let split_lo = ((at + 1u) * depth) >> shift;
        let split_hi = min(((at + 1u) * depth + size - 1u) >> shift, depth);
        let hi = min(((at + 2u) * depth + size - 1u) >> shift, depth);
        texels = vec4f(
            hiz_gather(lo, split_hi),
            hiz_gather(vec2u(split_lo.x, lo.y), vec2u(hi.x, split_hi.y)),
            hiz_gather(vec2u(lo.x, split_lo.y), vec2u(split_hi.x, hi.y)),
            hiz_gather(split_lo, hi));
        textureStore(hiz_dst, at, vec4f(texels.x, 0.0, 0.0, 0.0));
        if (at.x + 1u < size.x) {
            textureStore(hiz_dst, at + vec2u(1u, 0u), vec4f(texels.y, 0.0, 0.0, 0.0));
        }

        if (at.y + 1u < size.y) {
            textureStore(hiz_dst, at + vec2u(0u, 1u), vec4f(texels.z, 0.0, 0.0, 0.0));
        }

        if (all(at + 1u < size)) {
            textureStore(hiz_dst, at + 1u, vec4f(texels.w, 0.0, 0.0, 0.0));
        }
    }

    let result = min(min(texels.x, texels.y), min(texels.z, texels.w));
    if (all(id < textureDimensions(hiz_dst1))) {
        textureStore(hiz_dst1, id, vec4f(result, 0.0, 0.0, 0.0));
    }

    hiz_tile[local.y * 8u + local.x] = result;
    workgroupBarrier();
    let two = hiz_next(local.xy, 4u, textureDimensions(hiz_dst1));
    let at_two = group.xy * 4u + local.xy;
    if (all(local.xy < vec2u(4u)) && all(at_two < textureDimensions(hiz_dst2))) {
        textureStore(hiz_dst2, at_two, vec4f(two, 0.0, 0.0, 0.0));
    }

    let three = hiz_next(local.xy, 2u, textureDimensions(hiz_dst2));
    let at_three = group.xy * 2u + local.xy;
    if (all(local.xy < vec2u(2u)) && all(at_three < textureDimensions(hiz_dst3))) {
        textureStore(hiz_dst3, at_three, vec4f(three, 0.0, 0.0, 0.0));
    }
}

// Next four levels of the pyramid: the farthest depth of the two by two texels below a texel,
// one by two once an axis is down to one texel.
@compute @workgroup_size(8, 8)
fn hiz_reduce(
    @builtin(local_invocation_id) local: vec3u,
    @builtin(workgroup_id) group: vec3u)
{
    let size = textureDimensions(hiz_dst);
    let id = group.xy * 8u + local.xy;
    var result = 1.0;
    if (all(id < size)) {
        let src = textureDimensions(hiz_src) - 1u;
        let a = min(id * 2u, src);
        let b = min(id * 2u + 1u, src);
        result = min(
            min(textureLoad(hiz_src, a, 0).r, textureLoad(hiz_src, vec2u(b.x, a.y), 0).r),
            min(textureLoad(hiz_src, vec2u(a.x, b.y), 0).r, textureLoad(hiz_src, b, 0).r));
        textureStore(hiz_dst, id, vec4f(result, 0.0, 0.0, 0.0));
    }

    hiz_tile[local.y * 8u + local.x] = result;
    hiz_rest(local.xy, group.xy, size);
}
