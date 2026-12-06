// The ground map of a scene (gpu_ground.c): the local height of its sampled terrain at each
// texel of a window around the render origin, the local height of world height 0 where the
// terrain has no tile. Mesh layers read it to measure their altitude above the ground.

#include "include/terrain_sample.wgsl"

// The window: absolute x and z of the first texel in whole meters and their rest, texels
// along an edge, meters between texels and the local height of world height 0
struct GroundParams {
    whole: vec4i,
    rest: vec4f,
};

@group(1) @binding(0) var<uniform> ground: GroundParams;
@group(1) @binding(1) var ground_out: texture_storage_2d<r32float, write>;

@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) id: vec3u) {
    let size = u32(ground.whole.z);
    if (id.x >= size || id.y >= size) {
        return;
    }
    let s = terrain_sample(ground.whole.xy, ground.rest.xy + vec2f(id.xy) * ground.rest.z);
    let y = select(ground.rest.w, s.y, s.found);
    textureStore(ground_out, vec2i(id.xy), vec4f(y, 0.0, 0.0, 1.0));
}
