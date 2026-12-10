fn box_tex_curvature_tap(t: texture_2d<f32>, texel: vec2i, o: vec2f) -> f32 {
    if (box_texgraph_stage.domain == 1u) {
        let frame = box_texgraph_sphere_frame(texel);
        let len = length(o);
        let angle = len * box_texgraph_texel_angle().x;
        let dir = (frame[1] * o.x - frame[2] * o.y) / len;
        let d = frame[0] * cos(angle) + dir * sin(angle);
        return box_texgraph_bilinear(t, box_texgraph_sphere_position(d)).x;
    }

    var off = o;
    if (box_texgraph_stage.domain == 2u) {
        let world = box_texgraph_stage.world;
        off.y *= world.x / world.y;
    }

    return box_texgraph_bilinear(t, vec2f(texel) + 0.5 + off).x;
}

fn box_tex_curvature(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, texel: vec2i,
    height: texture_2d<f32>) -> vec4f {
    var c = 0.0;
    if (box_texgraph_has(height)) {
        let strength = bitcast<f32>(p[0].x);
        let unit = box_texgraph_unit();
        let r = max(bitcast<f32>(p[0].y) * unit, 1.0);
        let e = r * 0.70710678118654752;
        let h = box_texgraph_load(height, texel).x;
        var sum = box_tex_curvature_tap(height, texel, vec2f(r, 0.0));
        sum += box_tex_curvature_tap(height, texel, vec2f(-r, 0.0));
        sum += box_tex_curvature_tap(height, texel, vec2f(0.0, r));
        sum += box_tex_curvature_tap(height, texel, vec2f(0.0, -r));
        sum += box_tex_curvature_tap(height, texel, vec2f(e, e));
        sum += box_tex_curvature_tap(height, texel, vec2f(-e, e));
        sum += box_tex_curvature_tap(height, texel, vec2f(e, -e));
        sum += box_tex_curvature_tap(height, texel, vec2f(-e, -e));
        c = 4.0 * (sum / 8.0 - h) * (unit / r) * (unit / r) * strength;
    }
    return vec4f(clamp(-c, 0.0, 1.0), clamp(c, 0.0, 1.0), 0.5 + 0.5 * clamp(c, -1.0, 1.0), 1.0);
}
