// Resolve pass of the effect chain of a view: applies the pointwise steps of the chain since its
// last pass (post.wgsl) to the image in one pass and writes the next image or the target. The
// steps are override constants, so each set of steps compiles to its own pipeline; without
// steps it copies the image, which is how a view writes its HDR image into its target. The
// output is linear; the target encodes it.
#include "include/fullscreen.wgsl"
#include "include/post.wgsl"

@group(0) @binding(0) var input_texture: texture_2d<f32>;

@fragment fn fs(v: FullscreenOut) -> @location(0) vec4f {
    let c = textureLoad(input_texture, vec2i(v.pos.xy), 0);
    return post_apply(c, v.pos.xy, v.uv);
}
