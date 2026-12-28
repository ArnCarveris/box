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
// time of the world (UnscaledTime), and the seconds of a fade (w, 0 for none). During a fade
// p[3] holds the clip it fades from (x, below 0 for none), the time of that clip it holds (y)
// and the time zw of the clock at which the fade started. The time is a function of the clocks
// of the frame, so a record is written when its Animator is set, not while it plays or fades.
//
// An instance with a SkinPose has SKIN_POSED in p[3].x and is drawn in that pose instead of its
// clip. From p[4] on is a packed vector per bone (box_skin_pose_pack).
#pragma once
#include "surface.wgsl"

// Surface kind of a skinned mesh (BOX_SKIN_SURFACE)
const SKIN_SURFACE: f32 = 17.0;

// Seconds the high part of the clock counts in (BOX_RENDER_SKIN_CLOCK)
const SKIN_CLOCK: f32 = 1024.0;

// Clip an instance with a SkinPose fades from (BOX_RENDER_SKIN_POSED)
const SKIN_POSED: f32 = -2.0;

// Distance along an axis that a packed bone can be moved by (BOX_SKIN_POSE_REACH)
const SKIN_POSE_REACH: f32 = 8.0;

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

// Seconds of the clock of the instance of surface_data since the time split into hi and lo.
fn skin_since(hi: f32, lo: f32) -> f32 {
    let clock = select(skin_clock.xy, skin_clock.zw, surface_data.p[2].z > 0.5);
    return (clock.x - hi) * SKIN_CLOCK + (clock.y - lo);
}

// Time of the clip of the instance of surface_data, wrapped by its mode into its duration.
fn skin_time(duration: f32) -> f32 {
    let state = surface_data.p[1];
    let x = state.x + state.y * skin_since(state.z, state.w);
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

// The two poses of a clip around a time and how far the time is from the first to the next.
struct SkinPoses {
    first: u32,
    next: u32,
    t: f32,
};

// The poses of a clip around the time of the clip of the instance of surface_data, or around a
// held time.
fn skin_poses(clip: f32, held: bool, time: f32) -> SkinPoses {
    let header = surface_assets[surface_asset_base + 0];
    let record = surface_assets[surface_asset_base + 1u + u32(clip)];
    let last = max(record.y - 1.0, 0.0);
    var at = 0.0;
    if (record.z > 0.0) {
        let x = select(skin_time(record.z), clamp(time, 0.0, record.z), held);
        at = clamp(x / record.z * last, 0.0, last);
    }
    let pose = floor(at);
    let stride = u32(header.y) * 3u;
    return SkinPoses(u32(record.x) + u32(pose) * stride,
        u32(record.x) + u32(min(pose + 1.0, last)) * stride, at - pose);
}

// The rows of the matrix that moves a bone
struct SkinRows {
    r0: vec4f,
    r1: vec4f,
    r2: vec4f,
};

// The matrix of a bone of the SkinPose of the instance of surface_data (box_skin_pose_pack).
fn skin_pose(bone: u32) -> SkinRows {
    let v = vec4u(surface_data.p[4u + bone]);
    let t = (vec3f(v.xyz & vec3u(0xFFFFu)) / 65535.0 * 2.0 - 1.0) * SKIN_POSE_REACH;
    let low = vec3u(v.w >> 2u, v.w >> 9u, v.w >> 16u) & vec3u(127u);
    let c = (vec3f((v.xyz >> vec3u(16u)) * 128u + low) / 32767.0 * 2.0 - 1.0) * 0.70710678;
    let l = sqrt(max(1.0 - dot(c, c), 0.0));
    var q = vec4f(c, l);
    switch (v.w & 3u) {
        case 0u: { q = vec4f(l, c); }
        case 1u: { q = vec4f(c.x, l, c.yz); }
        case 2u: { q = vec4f(c.xy, l, c.z); }
        default: {}
    }
    let a = q.xyz * 2.0;
    let d = q.xyz * a;
    let s = vec3f(q.x * a.y, q.x * a.z, q.y * a.z);
    let w = q.w * a;
    return SkinRows(vec4f(1.0 - d.y - d.z, s.x - w.z, s.y + w.y, t.x),
        vec4f(s.x + w.z, 1.0 - d.x - d.z, s.z - w.x, t.y),
        vec4f(s.y - w.y, s.z + w.x, 1.0 - d.x - d.y, t.z));
}

// A row of the matrix of a bone in poses, mixed from the first to the next.
fn skin_row(poses: SkinPoses, bone: u32, row: u32) -> vec4f {
    let a = poses.first + bone * 3u + row;
    let b = poses.next + bone * 3u + row;
    return mix(surface_assets[surface_asset_base + a], surface_assets[surface_asset_base + b],
        poses.t);
}

// A vertex of the bind pose of the instance of surface_data moved to the pose of its clip now:
// the two poses around its time, mixed, of each bone of the vertex by its weight. During a fade
// the pose of the clip it fades from is mixed in, less as the fade goes on. Without a clip a
// SkinPose still applies.
fn skin_vertex(position: vec3f, normal: vec3f) -> SkinVertex {
    var result = SkinVertex(position, normal);
    let clip = surface_data.p[2].x;
    let clips = surface_assets[surface_asset_base + 0].x;
    let fade = surface_data.p[3];
    let posed = fade.x == SKIN_POSED;
    let playing = clip >= 0.0 && clip < clips;
    if (!skin_data || !(playing || posed)) {
        return result;
    }
    var poses = SkinPoses(0u, 0u, 0.0);
    if (playing) {
        poses = skin_poses(clip, false, 0.0);
    }
    var w = 1.0;
    if (surface_data.p[2].w > 0.0 && fade.x >= 0.0 && fade.x < clips) {
        w = smoothstep(0.0, 1.0, clamp(skin_since(fade.z, fade.w) / surface_data.p[2].w,
            0.0, 1.0));
    }
    let fading = w < 1.0;
    var prior = poses;
    if (fading && !posed) {
        prior = skin_poses(fade.x, true, fade.y);
    }
    var r0 = vec4f(0.0);
    var r1 = vec4f(0.0);
    var r2 = vec4f(0.0);
    for (var i = 0u; i < 4u; i++) {
        let weight = skin_weights[i];
        if (weight <= 0.0) {
            continue;
        }
        let bone = u32(skin_bones[i]);
        var b0: vec4f;
        var b1: vec4f;
        var b2: vec4f;
        if (posed) {
            let pose = skin_pose(bone);
            b0 = pose.r0;
            b1 = pose.r1;
            b2 = pose.r2;
        } else {
            b0 = skin_row(poses, bone, 0u);
            b1 = skin_row(poses, bone, 1u);
            b2 = skin_row(poses, bone, 2u);
        }
        if (fading) {
            b0 = mix(skin_row(prior, bone, 0u), b0, w);
            b1 = mix(skin_row(prior, bone, 1u), b1, w);
            b2 = mix(skin_row(prior, bone, 2u), b2, w);
        }
        r0 += b0 * weight;
        r1 += b1 * weight;
        r2 += b2 * weight;
    }
    let p = vec4f(position, 1.0);
    result.position = vec3f(dot(r0, p), dot(r1, p), dot(r2, p));
    let n = vec3f(dot(r0.xyz, normal), dot(r1.xyz, normal), dot(r2.xyz, normal));
    result.normal = n / max(length(n), 1e-6);
    return result;
}
