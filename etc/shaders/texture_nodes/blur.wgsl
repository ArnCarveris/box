// The TexBlur node: a gaussian along x in pass 0, along y in pass 1, normalized by
// the sum of its weights. At most BOX_TEX_BLUR_TAPS taps on each side; a larger reach spaces
// them further apart, between texels.

const BOX_TEX_BLUR_TAPS: i32 = 64;

fn box_tex_blur_tap(t: texture_2d<f32>, texel: vec2i, axis: u32, offset: f32) -> vec4f {
    let o = floor(offset);
    let f = offset - o;
    let dir = select(vec2i(0, 1), vec2i(1, 0), axis == 0u);
    let a = texel + dir * i32(o);
    return mix(box_texgraph_load_poles(t, a), box_texgraph_load_poles(t, a + dir), f);
}

fn box_tex_blur_axis(t: texture_2d<f32>, texel: vec2i, axis: u32, radius: f32) -> vec4f {
    if (radius <= 0.0) {
        return box_texgraph_load_poles(t, texel);
    }
    let taps = clamp(i32(ceil(radius - 1e-3)), 1, BOX_TEX_BLUR_TAPS);
    let spacing = radius / f32(taps);
    let sigma = radius / 3.0;
    var sum = vec4f(0.0);
    var total = 0.0;
    for (var k = -taps; k <= taps; k ++) {
        let o = f32(k) * spacing;
        let w = exp(-0.5 * o * o / (sigma * sigma));
        sum += w * box_tex_blur_tap(t, texel, axis, o);
        total += w;
    }
    return sum / total;
}

fn box_tex_blur(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, texel: vec2i,
    pass_index: u32, prev: texture_2d<f32>, t0: texture_2d<f32>) -> vec4f {
    let radius = max(bitcast<f32>(p[0].x), 0.0) * box_texgraph_unit();
    let sphere = box_texgraph_stage.domain == 1u;
    if (pass_index == 0u) {
        if (!box_texgraph_has(t0)) {
            return i[0];
        }
        var r = radius;
        if (sphere) {
            let s = cos(box_texgraph_lonlat(vec2f(texel) + 0.5).y);
            r = min(radius / max(s, 1e-6), box_texgraph_half_turn());
        }
        return box_tex_blur_axis(t0, texel, 0u, r);
    }
    if (box_texgraph_stage.domain == 2u) {
        let world = box_texgraph_stage.world;
        return box_tex_blur_axis(prev, texel, 1u, radius * world.x / world.y);
    }
    let angle = box_texgraph_texel_angle();
    return box_tex_blur_axis(prev, texel, 1u,
        select(radius, radius * angle.x / angle.y, sphere));
}
