#include "include/lights.wgsl"
#include "include/shadow.wgsl"
#include "include/fullscreen.wgsl"
#include "include/cascade_color.h"

const CASCADE_TINT: f32 = 0.2;

@group(0) @binding(0) var<uniform> view: View;

@group(1) @binding(0) var depth_map: texture_depth_2d;

fn cascade_color(index: u32) -> vec3f {
    var colors = array<vec3f, 4>(
        vec3f(BOX_CASCADE_COLOR_0),
        vec3f(BOX_CASCADE_COLOR_1),
        vec3f(BOX_CASCADE_COLOR_2),
        vec3f(BOX_CASCADE_COLOR_3)
    );
    return colors[min(index, 3u)];
}

@fragment fn fs(in: FullscreenOut) -> @location(0) vec4f {
    let depth = textureLoad(depth_map, vec2i(in.pos.xy), 0);
    if (depth <= 0.0) {
        discard;
    }

    let ndc = vec2f(in.uv.x * 2.0 - 1.0, 1.0 - in.uv.y * 2.0);
    let world = view.inv_view_proj * vec4f(ndc, depth, 1.0);
    let p = world.xyz / world.w;
    let count = view.shadow_config.x;
    let view_depth = dot(view.shadow_plane, vec4f(p, 1.0));
    if (view_depth >= view.shadow_params.y) {
        discard;
    }

    var index = count;
    var edge = 0.0;
    for (var i = 0u; i < count; i++) {
        edge = shadow_box_edge(i, p);
        if (edge >= 0.0) {
            index = i;
            break;
        }
    }

    if (index == count) {
        discard;
    }

    let band = view.shadow_edge.y;
    let next = index + 1u;
    var color = cascade_color(index);
    if (edge < band && next < count && shadow_box_edge(next, p) >= 0.0) {
        color = mix(cascade_color(next), color, smoothstep(0.0, band, edge));
    }

    let span = max(view.shadow_params.y - view.shadow_params.x, 1e-4);
    let fade = clamp((view_depth - view.shadow_params.x) / span, 0.0, 1.0);
    let alpha = CASCADE_TINT * (1.0 - fade);
    return vec4f(color * alpha, alpha);
}
