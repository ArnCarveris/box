// The background draw of the height fog of a view (include/height_fog.wgsl): one fullscreen
// triangle at the clear depth after the sky and the stars, which passes only where no geometry
// was drawn and covers the image with the fog of a ray that never ends, its alpha raised by the
// share the fog replaces.
#include "include/fullscreen.wgsl"
#include "include/height_fog.wgsl"

@group(0) @binding(0) var<uniform> view: View;

@fragment
fn fs(in: FullscreenOut) -> @location(0) vec4f {
    let f = height_fog(in.pos.xy * view.viewport.zw, 0.0);
    return vec4f(f.rgb * f.a, f.a);
}
