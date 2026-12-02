// The TexImage node: its texture at the uv of coords on the plane, at the
// equirectangular uv of the direction of coords on the sphere, wrapped or clamped

fn box_tex_image(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f,
    t: texture_2d<f32>) -> vec4f {
    var uv = i[0].xy;
    if (box_texgraph_stage.domain == 1u) {
        uv = box_texgraph_equirect(i[0].xyz);
    }
    return box_texgraph_sample(t, uv, bitcast<i32>(p[0].x) == 0);
}
