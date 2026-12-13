// Receiver masks of the cascades of a view (gpu_receivers.c): marks the texels of each cascade
// that hold a surface the view drew, a blended surface in front of it, or a grass blade it draws,
// then copies the masks into the receivers texture the cull pass reads.

#include "include/receiver_mark.wgsl"

@group(0) @binding(15) var<uniform> receiver_view: Receivers;
@group(0) @binding(16) var receiver_depth: texture_depth_2d;
@group(0) @binding(17) var<storage, read_write> receiver_masks: array<atomic<u32>>;
@group(0) @binding(18) var receiver_out: texture_storage_2d<r32uint, write>;
@group(0) @binding(19) var<storage, read_write> receiver_kept: array<u32>;
@group(0) @binding(20) var receiver_blended: texture_depth_2d;
@group(0) @binding(21) var<storage, read> receiver_blades: array<vec4f>;
@group(0) @binding(22) var<storage, read> receiver_counters: array<u32, 16>;

// Bounds of the texels of each cascade the surfaces of a workgroup cover: x and y of the first
// texel, then of the last.
var<workgroup> receiver_tile: array<atomic<i32>, 16>;

// Light space position of a clip space position of the view in a cascade.
fn receiver_light(c: u32, clip: vec4f) -> vec3f {
    let p = receiver_view.clip[c] * clip;
    return p.xyz / p.w;
}

// Texel of the mask of a cascade a light space position falls in, clamped to the mask.
fn receiver_light_texel(p: vec3f) -> vec2i {
    return receiver_texels(p.xy, p.xy).xy;
}

// Add the texel of a clip space position in a cascade to a span, or mark it when direct.
fn receiver_span(
    c: u32,
    clip: vec4f,
    lo: ptr<function, array<vec2i, 4>>,
    hi: ptr<function, array<vec2i, 4>>,
    direct: bool)
{
    let t = receiver_light_texel(receiver_light(c, clip));
    if (direct) {
        receiver_mark(c, t, t);
    } else {
        (*lo)[c] = min((*lo)[c], t);
        (*hi)[c] = max((*hi)[c], t);
    }
}

// Add the texels of a clip space position of a surface to the spans of the cascades its shadow
// lookup reads, as shadow_factor picks them: the first whose box holds it, and the next one when
// it is near the edge. Positions within the slack of an edge count on both sides of it.
// Returns the first and the last cascade, x past y for a position no cascade holds.
fn receiver_point(
    clip: vec4f,
    lo: ptr<function, array<vec2i, 4>>,
    hi: ptr<function, array<vec2i, 4>>,
    direct: bool) -> vec2u
{
    let count = receiver_view.info.x;
    var result = vec2u(1u, 0u);
    for (var c = 0u; c < count; c++) {
        let p = receiver_light(c, clip);
        let edge = receiver_box_edge(c, p);
        if (result.x <= result.y || edge >= -receiver_view.slack[c]) {
            let t = receiver_light_texel(p);
            if (direct) {
                receiver_mark(c, t, t);
            } else {
                (*lo)[c] = min((*lo)[c], t);
                (*hi)[c] = max((*hi)[c], t);
            }

            if (result.x <= result.y) {
                result.y = c;
                break;
            }

            result = vec2u(c, c);
            if (edge >= receiver_view.edge.y + receiver_view.slack[c]) {
                break;
            }
        }
    }

    return result;
}

// Clip space position of a pixel at a depth, w 0 for no surface or one past the shadow distance.
fn receiver_clip(p: vec2u, size: vec2u, depth: f32) -> vec4f {
    let uv = (vec2f(p) + 0.5) / vec2f(size);
    let clip = vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0);
    let distance = bitcast<f32>(receiver_view.info.w);
    let keep = depth > 0.0 &&
        dot(receiver_view.plane_clip, clip) / dot(receiver_view.world_w, clip) < distance;
    return select(vec4f(0.0), clip, keep);
}

// Add the texels of the surfaces of a pixel to the spans, or mark them when direct: those of the
// opaque surface, and when a blended one is in front of it, those of the stretch of the view ray
// from the blended surface to the opaque one, which holds every surface the pixel blends.
fn receiver_pixel(
    p: vec2u,
    size: vec2u,
    lo: ptr<function, array<vec2i, 4>>,
    hi: ptr<function, array<vec2i, 4>>,
    direct: bool)
{
    let o = textureLoad(receiver_depth, p, 0);
    let b = textureLoad(receiver_blended, p, 0);
    let back = receiver_clip(p, size, o);
    let front = receiver_clip(p, size, b);
    var range = vec2u(1u, 0u);
    if (back.w != 0.0) {
        range = receiver_point(back, lo, hi, direct);
    }

    if (b > o && front.w != 0.0) {
        let near = receiver_point(front, lo, hi, direct);
        if (back.w != 0.0 && near.x <= near.y) {
            let first = select(near.x, min(range.x, near.x), range.x <= range.y);
            let last = select(near.y, max(range.y, near.y), range.x <= range.y);
            for (var c = first; c <= last; c++) {
                receiver_span(c, back, lo, hi, direct);
                receiver_span(c, front, lo, hi, direct);
            }
        }
    }
}

// Mark the texels of the masks of a view that its surfaces fall in, 4 by 4 pixels per invocation.
// A workgroup whose surfaces cover few texels of a cascade marks the span around them once, an
// invocation whose own surfaces do marks its span, others mark the texels of each pixel.
@compute @workgroup_size(8, 8)
fn receivers_mark(
    @builtin(local_invocation_index) local: u32,
    @builtin(global_invocation_id) id: vec3u)
{
    let size = textureDimensions(receiver_depth);
    let count = receiver_view.info.x;
    if (local < 16u) {
        atomicStore(&receiver_tile[local], select(-1, i32(RECEIVER_TEXELS), local % 4u < 2u));
    }

    var lo: array<vec2i, 4>;
    var hi: array<vec2i, 4>;
    for (var c = 0u; c < 4u; c++) {
        lo[c] = vec2i(i32(RECEIVER_TEXELS));
        hi[c] = vec2i(-1);
    }

    let base = id.xy * 4u;
    for (var k = 0u; k < 16u; k++) {
        let p = base + vec2u(k & 3u, k >> 2u);
        if (all(p < size)) {
            receiver_pixel(p, size, &lo, &hi, false);
        }
    }

    workgroupBarrier();
    for (var c = 0u; c < count; c++) {
        if (hi[c].x >= 0) {
            atomicMin(&receiver_tile[c * 4u], lo[c].x);
            atomicMin(&receiver_tile[c * 4u + 1u], lo[c].y);
            atomicMax(&receiver_tile[c * 4u + 2u], hi[c].x);
            atomicMax(&receiver_tile[c * 4u + 3u], hi[c].y);
        }
    }

    workgroupBarrier();
    var direct = false;
    for (var c = 0u; c < count; c++) {
        let a = vec2i(atomicLoad(&receiver_tile[c * 4u]), atomicLoad(&receiver_tile[c * 4u + 1u]));
        let b = vec2i(atomicLoad(&receiver_tile[c * 4u + 2u]),
            atomicLoad(&receiver_tile[c * 4u + 3u]));
        if (b.x < 0) {
            continue;
        }

        let span = b - a + 1;
        if (span.x * span.y <= 64) {
            if (local < u32(span.y)) {
                let row = a.y + i32(local);
                receiver_mark(c, vec2i(a.x, row), vec2i(b.x, row));
            }

            continue;
        }

        let own = hi[c] - lo[c] + 1;
        if (hi[c].x < 0) {
            continue;
        }

        if (own.x * own.y <= 16) {
            receiver_mark(c, lo[c], hi[c]);
        } else {
            direct = true;
        }
    }

    for (var k = 0u; direct && k < 16u; k++) {
        let p = base + vec2u(k & 3u, k >> 2u);
        if (all(p < size)) {
            receiver_pixel(p, size, &lo, &hi, true);
        }
    }
}

// Copy the masks of a view into its rows of the receivers texture, a word per invocation, and
// into the masks of the layers its cascades keep. A cascade that keeps its render gets the
// texels its kept mask does not hold yet, which the mask then adds.
@compute @workgroup_size(64)
fn receivers_store(@builtin(global_invocation_id) id: vec3u) {
    let i = id.x;
    if (i < receiver_view.info.x * RECEIVER_WORDS) {
        var word = atomicLoad(&receiver_masks[receiver_view.info.y + i]);
        if (receiver_view.kept[i / RECEIVER_WORDS] != 0u) {
            let kept = receiver_kept[i];
            receiver_kept[i] = kept | word;
            word &= ~kept;
        } else {
            receiver_kept[i] = word;
        }

        textureStore(receiver_out, vec2u(i % RECEIVER_STRIDE,
            receiver_view.info.z + i / RECEIVER_STRIDE), vec4u(word, 0u, 0u, 0u));
    }
}

// Fill the masks of a view that drew no depth, so its cascades keep every caster.
@compute @workgroup_size(64)
fn receivers_fill(@builtin(global_invocation_id) id: vec3u) {
    let i = id.x;
    if (i < receiver_view.info.x * RECEIVER_WORDS) {
        receiver_kept[i] = 0xffffffffu;
        textureStore(receiver_out, vec2u(i % RECEIVER_STRIDE,
            receiver_view.info.z + i / RECEIVER_STRIDE), vec4u(0xffffffffu, 0u, 0u, 0u));
    }
}

// Mark the texels of the masks of a view that the blades of a Grass it draws can cover, a blade
// per invocation, a row of workgroups per level, each level a third of the blades: a blade
// reaches no farther from its base than its height plus its width.
@compute @workgroup_size(64)
fn receivers_grass(@builtin(global_invocation_id) id: vec3u) {
    let level = id.y;
    let capacity = arrayLength(&receiver_blades) / 12u;
    if (level >= 3u || id.x >= min(receiver_counters[level * 4u + 1u], capacity)) {
        return;
    }

    let blade = (level * capacity + id.x) * 4u;
    let base = receiver_blades[blade];
    let size = receiver_blades[blade + 1u];
    receiver_sphere(base.xyz, size.x + size.y);
}
