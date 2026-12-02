fn box_tex_step(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let types = p[0].x;
    let a = select(i[0], i[0].xxxx, (types & (1u << 0u)) != 0u);
    let b = select(i[1], i[1].xxxx, (types & (1u << 1u)) != 0u);
    return select(vec4f(0.0), vec4f(1.0), a >= b);
}
