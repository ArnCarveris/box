// Marking the receiver masks of a view (gpu_receivers.c). The includer declares receiver_view
// (Receivers) and receiver_masks (array<atomic<u32>>).
#pragma once

#include "receivers.wgsl"

// Set the bits of a span of texels of the mask of a cascade, grown by the reach of its lookups.
fn receiver_mark(c: u32, lo: vec2i, hi: vec2i) {
    let n = i32(RECEIVER_TEXELS) - 1;
    let grow = i32(receiver_view.grow[c]);
    let a = vec2u(clamp(lo - grow, vec2i(0), vec2i(n)));
    let b = vec2u(clamp(hi + grow, vec2i(0), vec2i(n)));
    let base = receiver_view.info.y + c * RECEIVER_WORDS;
    for (var y = a.y; y <= b.y; y++) {
        for (var w = a.x / 32u; w <= b.x / 32u; w++) {
            atomicOr(&receiver_masks[base + y * RECEIVER_ROW + w], receiver_bits(w, a.x, b.x));
        }
    }
}

// Distance of a light space position from the edge of the box of a cascade, as shadow_box_edge.
fn receiver_box_edge(c: u32, p: vec3f) -> f32 {
    let far_ = 1.0 - p.z * receiver_view.depth[c];
    let edge = 1.0 - receiver_view.edge.x - max(max(abs(p.x), abs(p.y)), far_);
    return select(edge, -1.0, p.z > 1.0);
}

// Mark the texels of the masks of the cascades the shadow lookups of the positions within a
// world space sphere can read, as shadow_factor picks them: those whose box can hold one, up to
// the first that holds them all and that they are not near the edge of.
fn receiver_sphere(center: vec3f, radius: f32) {
    let distance = bitcast<f32>(receiver_view.info.w);
    if (dot(receiver_view.plane, vec4f(center, 1.0)) - radius >= distance) {
        return;
    }

    for (var c = 0u; c < receiver_view.info.x; c++) {
        let p = (receiver_view.cascades[c] * vec4f(center, 1.0)).xyz;
        let r = radius * receiver_view.scale[c];
        let edge = receiver_box_edge(c, p);
        if (edge + r >= -receiver_view.slack[c]) {
            let span = receiver_texels(p.xy - r, p.xy + r);
            receiver_mark(c, span.xy, span.zw);
        }

        if (edge - r >= receiver_view.edge.y + receiver_view.slack[c]) {
            break;
        }
    }
}
