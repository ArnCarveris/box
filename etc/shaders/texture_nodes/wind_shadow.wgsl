// The TexWindShadow node: the sand wind drops at a texel. It walks upwind a step of a texel at
// a time and keeps the strongest shelter of an obstacle: its angle above the texel from
// angle_min to angle_max, faded with its distance from length_min to length_max heights and,
// with a distance node, only where the obstacle is deeper than taper per meter downwind. Then it
// walks downwind up to windward_reach for the first obstacle, against which a pile forms.

const BOX_TEX_WIND_SHADOW_STEPS: u32 = 512u;

fn box_tex_wind_shadow(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, texel: vec2i,
    t0: texture_2d<f32>, t1: texture_2d<f32>) -> vec4f {
    if (!box_texgraph_has(t0) || box_texgraph_load(t0, texel).x > 0.0) {
        return vec4f(0.0);
    }
    let dir = bitcast<vec2f>(p[0].xy);
    if (!(length(dir) > 1e-6)) {
        return vec4f(0.0);
    }
    let lo = tan(radians(clamp(bitcast<f32>(p[0].z), 0.0, 89.0)));
    let hi = max(tan(radians(clamp(bitcast<f32>(p[0].w), 0.0, 89.0))), lo + 1e-4);
    let length_min = max(bitcast<f32>(p[1].x), 0.0);
    let length_max = max(bitcast<f32>(p[1].y), length_min + 1e-4);
    let taper = bitcast<f32>(p[1].z);
    let reach = bitcast<f32>(p[1].w);
    let height_min = bitcast<f32>(p[2].x);
    let windward = bitcast<f32>(p[2].y);
    let windward_reach = bitcast<f32>(p[2].z);
    let has_distance = box_texgraph_has(t1) && taper > 0.0;

    var spacing = vec2f(1.0 / box_texgraph_unit());
    if (box_texgraph_stage.domain == 2u) {
        spacing = box_texgraph_stage.world.xy;
    }
    let meters = min(spacing.x, spacing.y);
    let step = normalize(dir) * meters / spacing;
    let center = vec2f(texel) + 0.5;

    var lee = 0.0;
    let steps = min(u32(ceil(max(reach, 0.0) / meters)), BOX_TEX_WIND_SHADOW_STEPS);
    for (var k = 1u; k <= steps; k ++) {
        let t = f32(k) * meters;
        let pos = center - step * f32(k);
        let h = box_texgraph_bilinear(t0, pos).x;
        if (h < height_min || h <= 0.0) {
            continue;
        }
        var side = 1.0;
        if (has_distance) {
            side = smoothstep(0.0, 2.0, -box_texgraph_bilinear(t1, pos).x - taper * t);
        }
        let fade = 1.0 - smoothstep(length_min * h, length_max * h, t);
        lee = max(lee, side * smoothstep(lo, hi, h / t) * fade);
    }

    var pile = 0.0;
    let ahead = min(u32(ceil(max(windward_reach, 0.0) / meters)), BOX_TEX_WIND_SHADOW_STEPS);
    for (var k = 1u; k <= ahead && windward > 0.0; k ++) {
        let t = f32(k) * meters;
        let h = box_texgraph_bilinear(t0, center + step * f32(k)).x;
        if (h <= 0.0) {
            continue;
        }
        if (h >= height_min) {
            pile = smoothstep(height_min, height_min + 4.0, h) * smoothstep(0.5, 2.0, t) *
                (1.0 - smoothstep(windward_reach * 0.35, windward_reach, t));
        }
        break;
    }

    return vec4f(clamp(max(lee, windward * pile), 0.0, 1.0), 0.0, 0.0, 0.0);
}
