// Receiver masks of the cascades of a view (gpu_receivers.c): marks the texels of each cascade
// that hold a surface the view drew, a blended surface in front of it, or a grass blade it draws,
// then copies the masks into the receivers texture the cull pass reads. The surfaces mark by
// blocks of 8 by 8 pixels: receivers_reduce finds the nearest and the farthest depth of each,
// receivers_blocks marks the light space bounds of the stretch of the view frustum between them,
// and receivers_wide marks the texels of the blocks whose bounds cover many.

#include "include/receiver_mark.wgsl"

@group(0) @binding(15) var<uniform> receiver_view: Receivers;
@group(0) @binding(16) var receiver_depth: texture_depth_2d;
@group(0) @binding(17) var<storage, read_write> receiver_masks: array<atomic<u32>>;
@group(0) @binding(18) var receiver_out: texture_storage_2d<r32uint, write>;
@group(0) @binding(19) var<storage, read_write> receiver_kept: array<u32>;
@group(0) @binding(20) var receiver_blended: texture_depth_2d;
@group(0) @binding(21) var<storage, read> receiver_blades: array<vec4u>;
@group(0) @binding(22) var<storage, read> receiver_counters: array<u32, 16>;
@group(0) @binding(23) var<storage, read_write> receiver_blocks: array<vec2u>;
@group(0) @binding(24) var<storage, read_write> receiver_wide_blocks: array<atomic<u32>>;
@group(0) @binding(25) var<storage, read_write> receiver_wide_args: array<atomic<u32>, 4>;
@group(0) @binding(26) var receiver_pyramid: texture_2d<f32>;
@group(0) @binding(27) var<storage, read> receiver_instances: array<vec4u>;

// Pixels along each axis of a block.
const RECEIVER_BLOCK: u32 = 8u;

// Bit of the nearest depth of a block that is set when it has a blended surface in front of an
// opaque one, which a depth as bits never has.
const RECEIVER_BLENDED: u32 = 0x80000000u;

// Ranges a block whose depths cover many texels splits them into, evenly in log depth.
const RECEIVER_RANGES: u32 = 4u;

// Most workgroups of a dispatch along x, which receivers_wide strides by.
const RECEIVER_WIDE_GROUPS: u32 = 65535u;

// Nearest and farthest depth of the surfaces of each block of a workgroup of receivers_reduce, as
// bits, the nearest 0 for a block without one, and whether one has blended surfaces.
var<workgroup> receiver_near: array<atomic<u32>, 16>;
var<workgroup> receiver_far: array<atomic<u32>, 16>;
var<workgroup> receiver_blend: array<atomic<u32>, 16>;

// Nearest and farthest depth of the surfaces of each range of the depths of the block of a
// workgroup of receivers_wide, as bits.
var<workgroup> receiver_range_near: array<atomic<u32>, 4>;
var<workgroup> receiver_range_far: array<atomic<u32>, 4>;

// 1 for a range of the block of a workgroup of receivers_wide whose pixels mark their texels.
var<workgroup> receiver_range_wide: array<u32, 4>;

// Blocks receivers_blocks listed.
var<workgroup> receiver_wide_count: u32;

// Light space position of a clip space position of the view in a cascade.
fn receiver_light(c: u32, clip: vec4f) -> vec3f {
    let p = receiver_view.clip[c] * clip;
    return p.xyz / p.w;
}

// Mark the texel of a light space position in the mask of a cascade.
fn receiver_mark_point(c: u32, p: vec3f) {
    let t = receiver_texels(p.xy, p.xy).xy;
    receiver_mark(c, t, t);
}

// Mark the texels of a clip space position of a surface in the cascades its shadow lookup reads,
// as shadow_factor picks them: the first whose box holds it, and the next one when it is near
// the edge. Positions within the slack of an edge count on both sides of it. Returns the first
// and the last cascade, x past y for a position no cascade holds.
fn receiver_point(clip: vec4f) -> vec2u {
    let count = receiver_view.info.x;
    var result = vec2u(1u, 0u);
    for (var c = 0u; c < count; c++) {
        let p = receiver_light(c, clip);
        let edge = receiver_box_edge(c, p);
        if (result.x <= result.y || edge >= -receiver_view.slack[c]) {
            receiver_mark_point(c, p);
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

// Mark the texels of the surfaces of a pixel: those of the opaque surface, and when a blended
// one is in front of it, those of both ends of the stretch of the view ray from the blended
// surface to the opaque one, which holds every surface the pixel blends.
fn receiver_pixel(p: vec2u, size: vec2u) {
    let o = textureLoad(receiver_depth, p, 0);
    let b = textureLoad(receiver_blended, p, 0);
    let back = receiver_clip(p, size, o);
    let front = receiver_clip(p, size, b);
    var range = vec2u(1u, 0u);
    if (back.w != 0.0) {
        range = receiver_point(back);
    }

    if (b > o && front.w != 0.0) {
        let near = receiver_point(front);
        if (back.w != 0.0 && near.x <= near.y) {
            let first = select(near.x, min(range.x, near.x), range.x <= range.y);
            let last = select(near.y, max(range.y, near.y), range.x <= range.y);
            for (var c = first; c <= last; c++) {
                receiver_mark_point(c, receiver_light(c, back));
                receiver_mark_point(c, receiver_light(c, front));
            }
        }
    }
}

// Mark the texels of the masks of the cascades a block of pixels can read, from the stretch of
// the view frustum between the nearest and the farthest depth of its surfaces at the centers of
// its pixels: those of the light space bounds of the stretch in each cascade whose box can hold
// a part of it, from the first up to the one past which no part picks a next. Returns whether the
// bounds cover more texels of a cascade than the pixels of the block mark, which then mark their
// own texels instead. A block whose nearest surfaces lie past the shadow distance marks nothing.
fn receiver_block(lo: vec2u, hi: vec2u, size: vec2u, near: f32, far_: f32, split: bool) -> bool {
    let count = receiver_view.info.x;
    let a = (vec2f(lo) + 0.5) / vec2f(size) * 2.0 - 1.0;
    let b = (vec2f(hi) + 0.5) / vec2f(size) * 2.0 - 1.0;
    let pad = 0.5 / f32(RECEIVER_TEXELS);
    let distance = bitcast<f32>(receiver_view.info.w);
    var within = false;
    for (var k = 0u; k < 4u; k++) {
        let clip = vec4f(select(a.x, b.x, (k & 1u) != 0u), select(-a.y, -b.y, (k & 2u) != 0u),
            near, 1.0);
        within = within ||
            dot(receiver_view.plane_clip, clip) / dot(receiver_view.world_w, clip) < distance;
    }

    if (!within) {
        return false;
    }

    var marked = false;
    var marks: array<vec4i, 4>;
    var spans = 0u;
    for (var c = 0u; c < count; c++) {
        var p_lo = vec3f(1e30);
        var p_hi = vec3f(-1e30);
        for (var k = 0u; k < 8u; k++) {
            let x = select(a.x, b.x, (k & 1u) != 0u);
            let y = select(-a.y, -b.y, (k & 2u) != 0u);
            let p = receiver_light(c, vec4f(x, y, select(near, far_, (k & 4u) != 0u), 1.0));
            p_lo = min(p_lo, p);
            p_hi = max(p_hi, p);
        }

        p_lo -= vec3f(pad, pad, 0.0);
        p_hi += vec3f(pad, pad, 0.0);
        let d = receiver_view.depth[c];
        let m = 1.0 - receiver_view.edge.x;
        let abs_lo = max(max(p_lo.xy, -p_hi.xy), vec2f(0.0));
        let abs_hi = max(abs(p_lo.xy), abs(p_hi.xy));
        let z_in = min(p_hi.z, 1.0);
        let edge_hi = select(m - max(max(abs_lo.x, abs_lo.y),
            min(1.0 - p_lo.z * d, 1.0 - z_in * d)), -1.0, p_lo.z > 1.0);
        let edge_lo = select(m - max(max(abs_hi.x, abs_hi.y),
            max(1.0 - p_lo.z * d, 1.0 - p_hi.z * d)), -1.0, p_hi.z > 1.0);
        if (marked || edge_hi >= -receiver_view.slack[c]) {
            let span = receiver_texels(p_lo.xy, p_hi.xy);
            let extent = span.zw - span.xy + 1;
            if (split && extent.x * extent.y > 16) {
                return true;
            }

            marks[c] = span;
            spans |= 1u << c;
            marked = true;
        }

        if (edge_lo >= receiver_view.edge.y + receiver_view.slack[c]) {
            break;
        }
    }

    for (var c = 0u; c < count; c++) {
        if ((spans & (1u << c)) != 0u) {
            receiver_mark(c, marks[c].xy, marks[c].zw);
        }
    }

    return false;
}

// Range of the depths of a block a depth falls in.
fn receiver_range(depth: f32, near: f32, far_: f32) -> u32 {
    let a = log2(far_);
    let t = (log2(depth) - a) / max(log2(near) - a, 1e-6);
    return min(u32(max(t, 0.0) * f32(RECEIVER_RANGES)), RECEIVER_RANGES - 1u);
}

// Find the nearest and the farthest depth of the surfaces of each block of a view, a workgroup
// per 4 by 4 blocks, an invocation per pixel of each block.
@compute @workgroup_size(8, 8)
fn receivers_reduce(
    @builtin(local_invocation_index) local: u32,
    @builtin(local_invocation_id) lid: vec3u,
    @builtin(workgroup_id) group: vec3u)
{
    let size = textureDimensions(receiver_depth);
    if (local < 16u) {
        atomicStore(&receiver_near[local], 0u);
        atomicStore(&receiver_far[local], 0xffffffffu);
        atomicStore(&receiver_blend[local], 0u);
    }

    workgroupBarrier();
    let base = group.xy * 32u + lid.xy;
    for (var k = 0u; k < 16u; k++) {
        let p = base + 8u * vec2u(k & 3u, k >> 2u);
        if (all(p < size)) {
            let o = textureLoad(receiver_depth, p, 0);
            let b = textureLoad(receiver_blended, p, 0);
            let near = max(o, b);
            if (near > 0.0) {
                atomicMax(&receiver_near[k], bitcast<u32>(near));
                atomicMin(&receiver_far[k], bitcast<u32>(select(o, b, o == 0.0)));
            }

            if (b > o) {
                atomicStore(&receiver_blend[k], RECEIVER_BLENDED);
            }
        }
    }

    workgroupBarrier();
    let block = group.xy * 4u + vec2u(local & 3u, (local >> 2u) & 3u);
    let blocks = (size + RECEIVER_BLOCK - 1u) / RECEIVER_BLOCK;
    if (local < 16u && all(block < blocks)) {
        receiver_blocks[block.y * blocks.x + block.x] = vec2u(
            atomicLoad(&receiver_near[local]) | atomicLoad(&receiver_blend[local]),
            atomicLoad(&receiver_far[local]));
    }
}

// Find the blocks of a view with blended surfaces, which receivers_wide marks by pixel, a
// workgroup per 4 by 4 blocks, an invocation per pixel of each block. The other blocks are left
// to receivers_hiz.
@compute @workgroup_size(8, 8)
fn receivers_blended(
    @builtin(local_invocation_index) local: u32,
    @builtin(local_invocation_id) lid: vec3u,
    @builtin(workgroup_id) group: vec3u)
{
    let size = textureDimensions(receiver_blended);
    if (local < 16u) {
        atomicStore(&receiver_near[local], 0u);
    }

    workgroupBarrier();
    let base = group.xy * 32u + lid.xy;
    for (var k = 0u; k < 16u; k++) {
        let p = base + 8u * vec2u(k & 3u, k >> 2u);
        if (all(p < size)) {
            let b = textureLoad(receiver_blended, p, 0);
            if (b > 0.0) {
                atomicMax(&receiver_near[k], bitcast<u32>(b));
            }
        }
    }

    workgroupBarrier();
    let block = group.xy * 4u + vec2u(local & 3u, (local >> 2u) & 3u);
    let blocks = (size + RECEIVER_BLOCK - 1u) / RECEIVER_BLOCK;
    if (local < 16u && all(block < blocks)) {
        let near = atomicLoad(&receiver_near[local]);
        receiver_blocks[block.y * blocks.x + block.x] = vec2u(
            select(0u, near | RECEIVER_BLENDED, near != 0u), near);
    }
}

// Mark the texels of the masks of a view its opaque surfaces can read from the depth pyramid
// of its early depth prepass, a texel per invocation of the finest level whose texels cover at
// most a block: the light space bounds of the stretch of the view frustum over the texel at the
// farthest depth of the surfaces it covers.
@compute @workgroup_size(64)
fn receivers_hiz(@builtin(global_invocation_id) id: vec3u) {
    let size = textureDimensions(receiver_depth);
    let first = textureDimensions(receiver_pyramid, 0);
    let levels = textureNumLevels(receiver_pyramid);
    var level = 0u;
    while (level + 1u < min(levels, 4u) &&
        (size.x << (level + 1u)) <= first.x * RECEIVER_BLOCK &&
        (size.y << (level + 1u)) <= first.y * RECEIVER_BLOCK)
    {
        level++;
    }

    let dims = max(first >> vec2u(level), vec2u(1u));
    if (id.x >= dims.x * dims.y) {
        return;
    }

    let t = vec2u(id.x % dims.x, id.x / dims.x);
    let far_ = textureLoad(receiver_pyramid, t, i32(level)).g;
    if (far_ <= 0.0) {
        return;
    }

    let lo = (t * size) / dims;
    let hi = min(((t + 1u) * size + dims - 1u) / dims, size) - 1u;
    receiver_block(lo, max(hi, lo), size, far_, far_, false);
}

// Mark the texels of the masks of a view the blocks of its surfaces can read, a block per
// invocation, and list the blocks whose bounds cover many texels for receivers_wide.
@compute @workgroup_size(64)
fn receivers_blocks(@builtin(global_invocation_id) id: vec3u) {
    let size = textureDimensions(receiver_depth);
    let blocks = (size + RECEIVER_BLOCK - 1u) / RECEIVER_BLOCK;
    if (id.x == 0u) {
        atomicStore(&receiver_wide_args[1], 1u);
        atomicStore(&receiver_wide_args[2], 1u);
    }

    if (id.x >= blocks.x * blocks.y) {
        return;
    }

    let depths = receiver_blocks[id.x];
    let near = depths.x & ~RECEIVER_BLENDED;
    if (near == 0u) {
        return;
    }

    let lo = vec2u(id.x % blocks.x, id.x / blocks.x) * RECEIVER_BLOCK;
    if ((depths.x & RECEIVER_BLENDED) != 0u ||
        receiver_block(lo, min(lo + RECEIVER_BLOCK - 1u, size - 1u), size, bitcast<f32>(near),
        bitcast<f32>(depths.y), true))
    {
        let i = atomicAdd(&receiver_wide_blocks[0], 1u);
        atomicStore(&receiver_wide_blocks[i + 1u], id.x);
        atomicMax(&receiver_wide_args[0], min(i + 1u, RECEIVER_WIDE_GROUPS));
    }
}

// Mark the texels of the masks of a view the surfaces of a block whose bounds cover many texels
// can read, a workgroup per block, an invocation per pixel: those of the bounds of the stretches
// of the ranges of its depths, of each pixel of a range whose bounds cover many too, or of each
// pixel of a block with blended surfaces.
@compute @workgroup_size(8, 8)
fn receivers_wide(
    @builtin(local_invocation_index) local: u32,
    @builtin(local_invocation_id) lid: vec3u,
    @builtin(workgroup_id) group: vec3u)
{
    let size = textureDimensions(receiver_depth);
    let blocks_x = (size.x + RECEIVER_BLOCK - 1u) / RECEIVER_BLOCK;
    if (local == 0u) {
        receiver_wide_count = atomicLoad(&receiver_wide_blocks[0]);
    }

    let count = workgroupUniformLoad(&receiver_wide_count);
    for (var w = group.x; w < count; w += RECEIVER_WIDE_GROUPS) {
        let index = atomicLoad(&receiver_wide_blocks[w + 1u]);
        let lo = vec2u(index % blocks_x, index / blocks_x) * RECEIVER_BLOCK;
        let hi = min(lo + RECEIVER_BLOCK - 1u, size - 1u);
        let depths = receiver_blocks[index];
        let blended = (depths.x & RECEIVER_BLENDED) != 0u;
        let near = bitcast<f32>(depths.x & ~RECEIVER_BLENDED);
        let far_ = bitcast<f32>(depths.y);
        let p = lo + lid.xy;
        let inside = all(p < size);
        if (local < RECEIVER_RANGES) {
            atomicStore(&receiver_range_near[local], 0u);
            atomicStore(&receiver_range_far[local], 0xffffffffu);
        }

        workgroupBarrier();
        var r = 0u;
        if (inside) {
            let o = textureLoad(receiver_depth, p, 0);
            r = receiver_range(o, near, far_);
            if (!blended && receiver_clip(p, size, o).w != 0.0) {
                atomicMax(&receiver_range_near[r], bitcast<u32>(o));
                atomicMin(&receiver_range_far[r], bitcast<u32>(o));
            }
        }

        workgroupBarrier();
        if (local < RECEIVER_RANGES) {
            let range_near = atomicLoad(&receiver_range_near[local]);
            receiver_range_wide[local] = select(0u, 1u, !blended && range_near != 0u &&
                receiver_block(lo, hi, size, bitcast<f32>(range_near),
                    bitcast<f32>(atomicLoad(&receiver_range_far[local])), true));
        }

        workgroupBarrier();
        if (inside && (blended || receiver_range_wide[r] != 0u)) {
            receiver_pixel(p, size);
        }

        workgroupBarrier();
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
// per invocation, a row of workgroups per level: the blades of the list of the level the cull of
// the view appended (grass_place.wgsl), the first instance of the lists and the instances a list
// holds after the draws of the levels. A blade reaches no farther from its base than its height
// plus its width.
@compute @workgroup_size(64)
fn receivers_grass(@builtin(global_invocation_id) id: vec3u) {
    let level = id.y;
    let capacity = receiver_counters[13];
    if (level >= 3u || id.x >= min(receiver_counters[level * 4u + 1u], capacity)) {
        return;
    }

    let instance = receiver_instances[receiver_counters[12] + level * capacity + id.x];
    let packed = receiver_blades[instance.x * 2u];
    let base = vec3f(bitcast<f32>(packed.x), bitcast<f32>(packed.y), bitcast<f32>(packed.z));
    let size = unpack2x16float(instance.y);
    receiver_sphere(base, size.x + size.y);
}
