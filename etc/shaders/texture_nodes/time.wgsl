// The TexTime node: the seconds of the world clock times its scale plus its offset

fn box_tex_time(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let scale = bitcast<f32>(p[0].x);
    let offset = bitcast<f32>(p[0].y);
    return vec4f(box_texgraph_stage.time * scale + offset, 0.0, 0.0, 0.0);
}
