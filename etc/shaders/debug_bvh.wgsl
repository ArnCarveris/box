// Boxes of the spatial index trees of the debug pass of a view (BvhDebug): instance k draws the
// 12 edges of box k of the view as lines placed by its pose, in the color of its tree, fainter
// with its depth and at half the alpha for the leaf of an entity.
#include "include/view.wgsl"
#include "include/box_edges.wgsl"

// Colors of the static, dynamic and UI tree, linear.
const STATIC_COLOR: vec3f = vec3f(0.1, 0.85, 0.15);
const DYNAMIC_COLOR: vec3f = vec3f(1.0, 0.35, 0.02);
const UI_COLOR: vec3f = vec3f(0.9, 0.1, 0.9);
// Color of the trees of the movers, linear.
const MOVER_COLOR: vec3f = vec3f(0.05, 0.85, 0.95);

// Bit of BvhBox.kind of the leaf of an entity, BOX_RENDER_DEBUG_BOX_LEAF.
const LEAF: u32 = 4u;

// Alpha of the root and of the boxes at FADE_DEPTH and below.
const ROOT_ALPHA: f32 = 1.0;
const DEEP_ALPHA: f32 = 0.35;
const FADE_DEPTH: f32 = 12.0;

// Colors of the lines of a portal world (BOX_RENDER_DEBUG_STYLE_*), linear.
const SPACE_HERE_COLOR: vec3f = vec3f(0.02, 0.6, 0.9);
const SPACE_SEEN_COLOR: vec3f = vec3f(0.05, 0.6, 0.12);
const PORTAL_PASSED_COLOR: vec3f = vec3f(0.1, 1.0, 0.2);
const PORTAL_SKY_COLOR: vec3f = vec3f(0.1, 0.9, 1.0);
const PORTAL_LEFT_OUT_COLOR: vec3f = vec3f(1.0, 0.6, 0.02);
const PORTAL_SHUT_COLOR: vec3f = vec3f(1.0, 0.08, 0.05);
const CLIPPED_COLOR: vec3f = vec3f(1.0, 1.0, 1.0);
const OCCLUDER_COLOR: vec3f = vec3f(0.7, 0.2, 1.0);
const FROZEN_COLOR: vec3f = vec3f(0.4, 0.9, 1.0);
const SPACE_UNSEEN_COLOR: vec3f = vec3f(0.35, 0.35, 0.4);

// Scale of the reversed depth of a line, which pulls it toward the camera so that a box on a
// surface is not hidden by it.
const DEPTH_PULL: f32 = 1.0005;

// Depth of the lines of a portal world as a fraction of the clip w, just in front of everything
// the depth test of the view can have: the depth is reversed.
const OVERLAY_DEPTH: f32 = 0.9999;

// A box, matching box_render_debug_box_t.
struct BvhBox {
    min: vec3f,
    // Tree: 0 static, 1 dynamic, 2 UI, 3 mover, with LEAF for the leaf of an entity
    kind: u32,
    max: vec3f,
    // Depth in its tree, 0 for the root
    depth: u32,
    // Index of the matrix in poses that places the box, 0 for the identity
    pose: u32,
    // Style of the lines of a portal world, 0 for the color of the tree
    style: u32,
    pad1: u32,
    pad2: u32,
};

// First box and pose of the view in the boxes and poses of the packet.
struct BvhRange {
    box_first: u32,
    pose_first: u32,
    pad0: u32,
    pad1: u32,
};

@group(0) @binding(0) var<uniform> view: View;
@group(1) @binding(0) var<storage, read> boxes: array<BvhBox>;
@group(1) @binding(1) var<storage, read> poses: array<mat4x4f>;
@group(1) @binding(2) var<uniform> bvh: BvhRange;

// Color of a style of the lines of a portal world.
fn style_color(style: u32) -> vec3f {
    var color = OCCLUDER_COLOR;
    if (style == 1u) {
        color = SPACE_HERE_COLOR;
    } else if (style == 2u) {
        color = SPACE_SEEN_COLOR;
    } else if (style == 3u) {
        color = PORTAL_PASSED_COLOR;
    } else if (style == 4u) {
        color = PORTAL_SKY_COLOR;
    } else if (style == 5u) {
        color = PORTAL_LEFT_OUT_COLOR;
    } else if (style == 6u) {
        color = PORTAL_SHUT_COLOR;
    } else if (style == 7u) {
        color = CLIPPED_COLOR;
    } else if (style == 9u) {
        color = FROZEN_COLOR;
    } else if (style == 10u) {
        color = SPACE_UNSEEN_COLOR;
    }

    return color;
}

struct LineOut {
    @builtin(position) pos: vec4f,
    @location(0) @interpolate(flat) color: vec4f,
};

// End i of the 12 edges of a box (box_edge_end).
fn box_corner(b: BvhBox, i: u32) -> vec3f {
    return mix(b.min, b.max, box_edge_end(i));
}

@vertex fn vs(@builtin(vertex_index) i: u32, @builtin(instance_index) instance: u32) ->
    LineOut
{
    let b = boxes[bvh.box_first + instance];
    let tree = b.kind & 3u;
    var color = STATIC_COLOR;
    if (tree == 1u) {
        color = DYNAMIC_COLOR;
    } else if (tree == 2u) {
        color = UI_COLOR;
    } else if (tree == 3u) {
        color = MOVER_COLOR;
    }

    var alpha = mix(ROOT_ALPHA, DEEP_ALPHA, saturate(f32(b.depth) / FADE_DEPTH));
    if ((b.kind & LEAF) != 0u) {
        alpha *= 0.5;
    }

    if (b.style != 0u) {
        color = style_color(b.style);
        alpha = 1.0;
    }

    var o: LineOut;
    let world = poses[bvh.pose_first + b.pose] * vec4f(box_corner(b, i % 24u), 1.0);
    o.pos = view.view_proj * world;
    o.pos.z *= DEPTH_PULL;
    if (b.style != 0u) {
        // The lines of a portal world are drawn over what is in front of them: they sit on the
        // surfaces of the rooms, and the rooms behind a wall are the point of them.
        o.pos.z = o.pos.w * OVERLAY_DEPTH;
    }

    o.color = vec4f(color * alpha, alpha);
    return o;
}

@fragment fn fs(in: LineOut) -> @location(0) vec4f {
    return in.color;
}
