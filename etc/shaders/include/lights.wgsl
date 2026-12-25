// The lights of the scene of a view, shared by the forward pass and the cluster
// pass. The light buffer holds the directional lights first, then the point and spot lights.
// The view frustum is cut into clusters: grid.x by grid.y tiles of the image and grid.z depth
// slices spaced logarithmically from cluster.z to cluster.w. The cluster buffer starts with the
// number of list entries the cluster pass allocated, then holds the offset and count word of
// every cluster, then the index list: a cluster lists cluster_lights(count) light indices from
// its offset, followed by cluster_probes(count) indices into the reflection probe buffer of the
// scene in blend order, at most CLUSTER_PROBES. The includer declares the View uniform as view.
#pragma once
#include "view.wgsl"
#include "light.wgsl"

#ifndef BOX_NO_REFLECTIONS
// A resident reflection probe of the scene, see box_render_reflection_probe_t. The influence
// and projection boxes are centered on center and oriented by axes.
struct ReflectionProbe {
    center: vec3f,
    blend: f32,
    // w of the first axis is the code of the sectors the probe lights (sector_shown)
    axes: array<vec4f, 3>,
    extent: vec3f,
    priority: i32,
    projection: vec3f,
    slot: u32,
    capture: vec3f,
    scene: u32,
    ready: u32,
    // Slot of the previous capture of the scene probe and its weight, fading out after the
    // probe followed the focus; fade 0 for none
    previous: u32,
    fade: f32,
    // 1 when the cubemap of the slot looks along axes, as for a probe a mover carries
    local: u32,
};
#endif

// Reflection probes a cluster lists at most.
const CLUSTER_PROBES: u32 = 8u;

// Bit of the count word of a cluster its probe count starts at; the lights are below it.
const CLUSTER_PROBE_SHIFT: u32 = 28u;

// Lights a cluster lists, from its count word.
fn cluster_lights(count: u32) -> u32 {
    return count & ((1u << CLUSTER_PROBE_SHIFT) - 1u);
}

#ifndef BOX_NO_REFLECTIONS
// Reflection probes a cluster lists after its lights, from its count word.
fn cluster_probes(count: u32) -> u32 {
    return count >> CLUSTER_PROBE_SHIFT;
}
#endif

// View space position with the depth in front of the camera as a positive z.
fn cluster_view_position(world: vec3f) -> vec3f {
    let p = view.view * vec4f(world, 1.0);
    return vec3f(p.x, p.y, -p.z);
}

fn cluster_count() -> u32 {
    return view.grid.x * view.grid.y * view.grid.z;
}

// Distance in front of the camera at which a depth slice starts.
fn cluster_slice_depth(slice: u32) -> f32 {
    let t = f32(slice) / f32(view.grid.z);
    return view.cluster.z * pow(view.cluster.w / view.cluster.z, t);
}

fn cluster_index(p: vec3f) -> u32 {
    let depth = max(p.z, 1e-4);
    var ndc = p.xy / view.cluster.xy;
    if (view.lights.w == 0u) {
        ndc = ndc / depth;
    }

    let fx = (ndc.x + 1.0) * 0.5 * f32(view.grid.x);
    let fy = (1.0 - ndc.y) * 0.5 * f32(view.grid.y);
    let fz = log(depth / view.cluster.z) / log(view.cluster.w / view.cluster.z) * f32(view.grid.z);
    let x = min(u32(max(fx, 0.0)), view.grid.x - 1u);
    let y = min(u32(max(fy, 0.0)), view.grid.y - 1u);
    let z = min(u32(max(fz, 0.0)), view.grid.z - 1u);
    return x + y * view.grid.x + z * view.grid.x * view.grid.y;
}

#ifndef BOX_NO_ENVIRONMENT
// A world direction in the frame of the environment of a view, which the view turns about +Y by
// its yaw as Rotation.y turns an entity.
fn environment_direction(d: vec3f) -> vec3f {
    let c = view.environment.y;
    let s = view.environment.z;
    return vec3f(c * d.x - s * d.z, d.y, s * d.x + c * d.z);
}
#endif
