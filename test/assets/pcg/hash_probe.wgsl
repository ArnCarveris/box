// Hashes of GPU placement for the Placement.ids test of test/gpu/render/src/Placement.c: per
// point an id, a word and a word, the hash of the id and the words, the random value of the id
// for the first word and the hash of the cell of the second and third word for the first.
#include "etc/shaders/include/terrain_sample.wgsl"
#include "etc/shaders/include/pcg_hash.wgsl"

@group(1) @binding(0) var<storage, read> probe_points: array<vec4u>;
@group(1) @binding(1) var<storage, read_write> probe_results: array<vec4u>;

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) id: vec3u) {
    let i = id.x;
    if (i >= arrayLength(&probe_points) || i >= arrayLength(&probe_results)) {
        return;
    }

    let p = probe_points[i];
    let h = pcg_hash(p.xy, p.z, p.w);
    let c = pcg_cell(p.x, bitcast<i32>(p.z), bitcast<i32>(p.w), p.y);
    probe_results[i] = vec4u(h.x, h.y, bitcast<u32>(pcg_random(p.xy, p.z)), c.x);
}
