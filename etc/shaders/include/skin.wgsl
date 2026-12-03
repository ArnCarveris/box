// Skinned meshes (Skin of box.animation): the vertices of the bind pose of a mesh, moved by the
// bones of each vertex to the pose of the clip its instance plays, the same in every pass that
// places them. The includer declares surface_assets and includes surface.wgsl.
//
// The surface assets of the mesh hold the poses (box_skin_clips): [0] the clips (x) and the
// bones (y), then a record per clip with its first vector (x), its poses (y) and its duration
// (z), then for every pose of a clip three vectors per bone, the rows of the matrix that moves a
// bind vertex of the bone to the pose.
//
// The surface of an instance holds its animation state (box_draws_skin): p[1] the time of the
// clip (x) at the time zw of its clock, which advances by y per second, and p[2] the clip (x,
// below 0 for none), the AnimationMode (y) and the clock (z): 0 for the game time, 1 for the
// time of the world (UnscaledTime). The time is a function of the clocks of the frame, so a
// record is written when its Animator is set, not while it plays.
#pragma once
#include "surface.wgsl"

// Surface kind of a skinned mesh (BOX_SKIN_SURFACE)
const SKIN_SURFACE: f32 = 17.0;

// Seconds the high part of the clock counts in (BOX_RENDER_SKIN_CLOCK)
const SKIN_CLOCK: f32 = 1024.0;

// Per vertex data of the vertex being placed and the clock of the frame, set by the _data
// entry points (skin_vertex_data); without them a skinned mesh stays in its bind pose.
var<private> skin_data: bool = false;
var<private> skin_bones: vec4f = vec4f(0.0);
var<private> skin_weights: vec4f = vec4f(0.0);
var<private> skin_clock: vec4f = vec4f(0.0);

// Make the bones (data0) and the weights (data1) of the vertex being placed and the clocks of
// the frame available to skin_vertex: the game time (xy, box_render_material_clock_t.skin_clock)
// and the time of the world (zw, skin_world_clock).
fn skin_vertex_data(bones: vec4f, weights: vec4f, clock: vec4f) {
    skin_data = true;
    skin_bones = bones;
    skin_weights = weights;
    skin_clock = clock;
}

struct SkinVertex {
    position: vec3f,
    normal: vec3f,
};

// Time of the clip of the instance of surface_data, wrapped by its mode into its duration.
fn skin_time(duration: f32) -> f32 {
    let state = surface_data.p[1];
    let clock = select(skin_clock.xy, skin_clock.zw, surface_data.p[2].z > 0.5);
    let since = (clock.x - state.z) * SKIN_CLOCK + (clock.y - state.w);
    let x = state.x + state.y * since;
    let mode = surface_data.p[2].y;
    if (mode == 0.0) {
        return clamp(x, 0.0, duration);
    }
    if (mode == 2.0) {
        let period = 2.0 * duration;
        let y = x - floor(x / period) * period;
        return select(y, period - y, y > duration);
    }
    return x - floor(x / duration) * duration;
}

// A vertex of the bind pose of the instance of surface_data moved to the pose of its clip now:
// the two poses around its time, mixed, of each bone of the vertex by its weight.
fn skin_vertex(position: vec3f, normal: vec3f) -> SkinVertex {
    var result = SkinVertex(position, normal);
    let clip = surface_data.p[2].x;
    let header = surface_assets[0];
    if (!skin_data || clip < 0.0 || clip >= header.x) {
        return result;
    }
    let record = surface_assets[1u + u32(clip)];
    let last = max(record.y - 1.0, 0.0);
    var at = 0.0;
    if (record.z > 0.0) {
        at = clamp(skin_time(record.z) / record.z * last, 0.0, last);
    }
    let pose = floor(at);
    let t = at - pose;
    let stride = u32(header.y) * 3u;
    let first = u32(record.x) + u32(pose) * stride;
    let next = u32(record.x) + u32(min(pose + 1.0, last)) * stride;
    var r0 = vec4f(0.0);
    var r1 = vec4f(0.0);
    var r2 = vec4f(0.0);
    for (var i = 0u; i < 4u; i++) {
        let w = skin_weights[i];
        if (w <= 0.0) {
            continue;
        }
        let a = first + u32(skin_bones[i]) * 3u;
        let b = next + u32(skin_bones[i]) * 3u;
        r0 += mix(surface_assets[a], surface_assets[b], t) * w;
        r1 += mix(surface_assets[a + 1u], surface_assets[b + 1u], t) * w;
        r2 += mix(surface_assets[a + 2u], surface_assets[b + 2u], t) * w;
    }
    let p = vec4f(position, 1.0);
    result.position = vec3f(dot(r0, p), dot(r1, p), dot(r2, p));
    let n = vec3f(dot(r0.xyz, normal), dot(r1.xyz, normal), dot(r2.xyz, normal));
    result.normal = n / max(length(n), 1e-6);
    return result;
}
