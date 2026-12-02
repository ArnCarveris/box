// Vertex stage of a triangle that covers the target, with uv (0, 0) at the top left.
#pragma once
#include "fullscreen_triangle.wgsl"

@vertex fn vs(@builtin(vertex_index) i: u32) -> FullscreenOut {
    return fullscreen(i);
}
