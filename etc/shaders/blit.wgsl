// Scales the scene texture of a target to the presented image.
#include "include/fullscreen.wgsl"

@group(0) @binding(0) var scene: texture_2d<f32>;
@group(0) @binding(1) var scene_sampler: sampler;

@fragment fn fs(v: FullscreenOut) -> @location(0) vec4f {
    return textureSample(scene, scene_sampler, v.uv);
}

@fragment fn fs_alpha(v: FullscreenOut) -> @location(0) vec4f {
    return vec4f(0.0, 0.0, 0.0, textureSample(scene, scene_sampler, v.uv).r);
}

// The level of an RGBA8Unorm texture below the level bound as scene, sampled as fs samples it at
// the center of each texel, for the textures whose levels average their stored values.
@group(0) @binding(2) var mip_level: texture_storage_2d<rgba8unorm, write>;

@compute @workgroup_size(8, 8)
fn mip(@builtin(global_invocation_id) id: vec3u) {
    let size = textureDimensions(mip_level);
    if (all(id.xy < size)) {
        let uv = (vec2f(id.xy) + 0.5) / vec2f(size);
        textureStore(mip_level, id.xy, textureSampleLevel(scene, scene_sampler, uv, 0.0));
    }
}
