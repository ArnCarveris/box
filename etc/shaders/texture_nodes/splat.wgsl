// The TexSplat node: its scalar input in every channel

fn box_tex_splat(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    return vec4f(i[0].x);
}
