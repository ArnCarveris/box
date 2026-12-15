// Opaque snapshot of transmission (gpu_transmission.c): every mip above 0 of the snapshot of a
// view renders fullscreen from the mip below it with the 13 tap downsample of Jimenez (Next
// Generation Post Processing in Call of Duty: Advanced Warfare), through a linear clamp
// sampler. Transmissive draws sample the pyramid at a level that follows their roughness.
#include "include/fullscreen.wgsl"
#include "include/downsample.wgsl"

@group(0) @binding(0) var src_tex: texture_2d<f32>;
@group(0) @binding(1) var src_smp: sampler;

@fragment fn fs_main(in: FullscreenOut) -> @location(0) vec4f {
    let stride = 1.0 / vec2f(textureDimensions(src_tex));
    return vec4f(downsample13(src_tex, src_smp, in.uv, stride, false), 1.0);
}
