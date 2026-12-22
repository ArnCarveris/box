#include "include/particle.wgsl"
#include "include/particle_draw.wgsl"
#include "include/receiver_mark.wgsl"

const SCAN_WORDS: u32 = 3u;
const ARGS: u32 = 4u;

struct Cull {
    planes: array<vec4f, 6>,
    clip_w: vec4f,
    pixel: vec4f,
    range: vec4u,
};

@group(0) @binding(0) var<uniform> cull: Cull;
@group(0) @binding(1) var<storage, read> blocks: array<EmitterBlock>;
@group(0) @binding(2) var<storage, read> particles: array<Particle>;
@group(0) @binding(3) var<storage, read> chunks: array<vec2u>;
@group(0) @binding(4) var<storage, read> curves: array<f32>;
@group(0) @binding(5) var<storage, read> runs: array<vec2u>;
@group(0) @binding(6) var<storage, read_write> scan: array<u32>;
@group(0) @binding(7) var<storage, read_write> args: array<u32>;
@group(0) @binding(8) var<storage, read_write> visible: array<u32>;
@group(0) @binding(9) var<uniform> receiver_view: Receivers;
@group(0) @binding(10) var<storage, read_write> receiver_masks: array<atomic<u32>>;

var<workgroup> masks: array<atomic<u32>, 2>;
var<workgroup> sums: array<u32, 256>;

fn reach(emitter: Emitter, p: Particle, t: f32, center: vec3f) -> f32 {
    let half_size = 0.5 * particle_drawn_size(emitter, p.index, t);
    if (emitter.look.x == PARTICLE_CARD) {
        let pixel = cull.pixel.x * max(dot(cull.clip_w, vec4f(center, 1.0)), 0.0) + cull.pixel.y;
        return half_size * (SQRT2 + 2.0 * CARD_REST_LIFT) + 0.5 * SQRT2 * CARD_MIN_PIXELS * pixel;
    }

    var stretched = 1.0;
    if (emitter.params.z > 0.0) {
        stretched = particle_stretch(emitter.params.z,
            length(particle_drawn_velocity(emitter, p, t)));
    }

    return half_size * sqrt(stretched * stretched + 1.0);
}

fn kept(chunk: vec2u, local: u32) -> bool {
    let emitter = blocks[chunk.x].emitter;
    let slot = chunk.y + local;
    if (slot >= emitter.pool.x) {
        return false;
    }

    let p = particles[emitter.gradient_max.z + slot];
    if (p.remaining == 0u) {
        return false;
    }

    let t = particle_life_age(
        particle_life(emitter.spawn.y, p.index, emitter.life.y, emitter.life.z), p.remaining);
    let center = particle_drawn_center(emitter, p);
    let radius = reach(emitter, p, t, center);
    for (var i = 0u; i < 6u; i++) {
        let plane = cull.planes[i];
        if (dot(plane.xyz, center) + plane.w + radius < 0.0) {
            return false;
        }
    }

    return true;
}

@compute @workgroup_size(64)
fn cull_test(
    @builtin(local_invocation_index) local: u32,
    @builtin(workgroup_id) group: vec3u,
    @builtin(num_workgroups) groups: vec3u)
{
    let c = group.y * groups.x + group.x;
    if (c >= cull.range.y) {
        return;
    }

    // Zeroed here rather than trusting the zero initialization of workgroup memory, which this
    // backend does not always do
    if (local < 2u) {
        atomicStore(&masks[local], 0u);
    }
    workgroupBarrier();

    let at = cull.range.x + c;
    if (kept(chunks[at], local)) {
        atomicOr(&masks[local / 32u], 1u << (local % 32u));
    }

    workgroupBarrier();
    if (local == 0u) {
        let low = atomicLoad(&masks[0]);
        let high = atomicLoad(&masks[1]);
        scan[at * SCAN_WORDS] = low;
        scan[at * SCAN_WORDS + 1u] = high;
        scan[at * SCAN_WORDS + 2u] = countOneBits(low) + countOneBits(high);
    }
}

@compute @workgroup_size(256)
fn cull_scan(
    @builtin(local_invocation_index) local: u32,
    @builtin(workgroup_id) group: vec3u,
    @builtin(num_workgroups) groups: vec3u)
{
    let r = group.y * groups.x + group.x;
    if (r >= cull.range.w) {
        return;
    }

    let run = runs[cull.range.z + r];
    let per = (run.y + 255u) / 256u;
    let first = min(local * per, run.y);
    let last = min(first + per, run.y);
    var own = 0u;
    for (var c = first; c < last; c++) {
        own += scan[(run.x + c) * SCAN_WORDS + 2u];
    }

    sums[local] = own;
    workgroupBarrier();
    for (var step = 1u; step < 256u; step *= 2u) {
        var add = 0u;
        if (local >= step) {
            add = sums[local - step];
        }

        workgroupBarrier();
        sums[local] += add;
        workgroupBarrier();
    }

    var offset = run.x * CHUNK + sums[local] - own;
    for (var c = first; c < last; c++) {
        let at = (run.x + c) * SCAN_WORDS + 2u;
        let count = scan[at];
        scan[at] = offset;
        offset += count;
    }

    if (local == 255u) {
        args[(cull.range.z + r) * ARGS + 1u] = sums[255];
    }
}

@compute @workgroup_size(64)
fn cull_write(
    @builtin(local_invocation_index) local: u32,
    @builtin(workgroup_id) group: vec3u,
    @builtin(num_workgroups) groups: vec3u)
{
    let c = group.y * groups.x + group.x;
    if (c >= cull.range.y) {
        return;
    }

    let at = cull.range.x + c;
    let low = scan[at * SCAN_WORDS];
    let mask = select(scan[at * SCAN_WORDS + 1u], low, local < 32u);
    let bit = local % 32u;
    if (((mask >> bit) & 1u) == 0u) {
        return;
    }

    let below = countOneBits(mask & ((1u << bit) - 1u)) +
        select(countOneBits(low), 0u, local < 32u);
    visible[scan[at * SCAN_WORDS + 2u] + below] = at * CHUNK + local;
}

// Mark the texels of the receiver masks of a view that its lit particles in the frustum cover,
// as they sample the shadow of the sun where they are drawn (particle_light).
@compute @workgroup_size(64)
fn cull_receivers(
    @builtin(local_invocation_index) local: u32,
    @builtin(workgroup_id) group: vec3u,
    @builtin(num_workgroups) groups: vec3u)
{
    let c = group.y * groups.x + group.x;
    if (c >= cull.range.y) {
        return;
    }

    let chunk = chunks[cull.range.x + c];
    let emitter = blocks[chunk.x].emitter;
    if (emitter.params.w <= 0.0 || !kept(chunk, local)) {
        return;
    }

    let p = particles[emitter.gradient_max.z + chunk.y + local];
    let t = particle_life_age(
        particle_life(emitter.spawn.y, p.index, emitter.life.y, emitter.life.z), p.remaining);
    let center = particle_drawn_center(emitter, p);
    receiver_sphere(center, reach(emitter, p, t, center));
}
