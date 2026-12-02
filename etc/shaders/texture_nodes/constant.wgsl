// The TexConstant node: its value

fn box_tex_constant(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    return bitcast<vec4f>(p[0]);
}
