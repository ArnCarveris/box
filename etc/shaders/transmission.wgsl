// Opaque snapshot of transmission (gpu_transmission.c). Before the transmissive draws that sample
// a snapshot, the view draws them depth tested into an occlusion query; gate turns its sample
// count into the dispatch arguments of the snapshot, all 0 when no fragment of them passed, so a
// snapshot nobody sees costs nothing. copy stores the image of the view into mip 0, copy_depth
// its depth with the first snapshot of the view that is taken, and downsample every mip above 0
// from the mip below it with the 13 tap downsample of Jimenez (Next Generation Post Processing in
// Call of Duty: Advanced Warfare), through a linear clamp sampler. Transmissive draws sample the
// pyramid at a level that follows their roughness.
#include "include/downsample.wgsl"

// The size of mip 0, the mips of the snapshot and whether the gate is the first of its view.
struct Gate {
    size: vec2u,
    mips: u32,
    first: u32,
};

// Workgroups of the dispatches of a snapshot, three words each: copy, copy_depth, then
// downsample per mip from 1. depth is 1 once a snapshot of the view copied the depth.
struct GateArgs {
    args: array<u32, 54>,
    depth: u32,
};

@group(0) @binding(0) var<storage, read> samples: array<u32, 2>;
@group(0) @binding(1) var<storage, read_write> gate_args: GateArgs;
@group(0) @binding(2) var<uniform> gate_info: Gate;

fn gate_dispatch(index: u32, size: vec2u, open: bool) {
    let groups = select(vec2u(0u), (max(size, vec2u(1u)) + vec2u(7u)) / 8u, open);
    gate_args.args[index * 3u] = groups.x;
    gate_args.args[index * 3u + 1u] = groups.y;
    gate_args.args[index * 3u + 2u] = 1u;
}

@compute @workgroup_size(1)
fn gate() {
    let open = samples[0] != 0u || samples[1] != 0u;
    let copied = gate_info.first == 0u && gate_args.depth != 0u;
    gate_dispatch(0u, gate_info.size, open);
    gate_dispatch(1u, gate_info.size, open && !copied);
    for (var i = 1u; i < gate_info.mips; i++) {
        gate_dispatch(i + 1u, gate_info.size >> vec2u(i), open);
    }
    gate_args.depth = select(0u, 1u, open || copied);
}

@group(0) @binding(3) var copy_src: texture_2d<f32>;
@group(0) @binding(4) var copy_dst: texture_storage_2d<rgba16float, write>;

@compute @workgroup_size(8, 8)
fn copy(@builtin(global_invocation_id) id: vec3u) {
    if (all(id.xy < textureDimensions(copy_dst))) {
        textureStore(copy_dst, id.xy, textureLoad(copy_src, id.xy, 0));
    }
}

@group(0) @binding(5) var depth_src: texture_depth_2d;
@group(0) @binding(6) var depth_dst: texture_storage_2d<r32float, write>;

@compute @workgroup_size(8, 8)
fn copy_depth(@builtin(global_invocation_id) id: vec3u) {
    if (all(id.xy < textureDimensions(depth_dst))) {
        textureStore(depth_dst, id.xy, vec4f(textureLoad(depth_src, id.xy, 0), 0.0, 0.0, 1.0));
    }
}

@group(0) @binding(7) var mip_src: texture_2d<f32>;
@group(0) @binding(8) var mip_smp: sampler;
@group(0) @binding(9) var mip_dst: texture_storage_2d<rgba16float, write>;

@compute @workgroup_size(8, 8)
fn downsample(@builtin(global_invocation_id) id: vec3u) {
    let size = textureDimensions(mip_dst);
    if (all(id.xy < size)) {
        let uv = (vec2f(id.xy) + 0.5) / vec2f(size);
        let stride = 1.0 / vec2f(textureDimensions(mip_src));
        textureStore(mip_dst, id.xy, vec4f(downsample13(mip_src, mip_smp, uv, stride, false),
            1.0));
    }
}
