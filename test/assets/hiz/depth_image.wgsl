// Writes a depth image into a depth texture, one depth per pixel, for the depth pyramid tests of
// test/gpu/render/src/Occlusion.c (box_gpu_inspect_depth).
#include "etc/shaders/include/fullscreen_triangle.wgsl"

override width: u32;

@group(0) @binding(0) var<storage, read> depths: array<f32>;

@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
    return fullscreen(i).pos;
}

@fragment fn fs(@builtin(position) p: vec4f) -> @builtin(frag_depth) f32 {
    let at = vec2u(p.xy);
    return depths[at.y * width + at.x];
}
