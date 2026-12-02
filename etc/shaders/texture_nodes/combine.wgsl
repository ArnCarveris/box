// The TexCombine node: its four scalars as the channels of a vector

fn box_tex_combine(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    return vec4f(i[0].x, i[1].x, i[2].x, i[3].x);
}
