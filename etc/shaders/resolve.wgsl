#include "include/fullscreen.wgsl"
#include "include/post.wgsl"

@group(0) @binding(0) var input_texture: texture_2d<f32>;

@fragment fn fs(v: FullscreenOut) -> @location(0) vec4f {
    let c = textureLoad(input_texture, vec2i(v.pos.xy), 0);
    return post_apply(c, v.pos.xy, v.uv, post.steps);
}
