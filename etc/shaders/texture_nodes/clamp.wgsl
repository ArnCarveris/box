fn box_tex_clamp(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let types = p[0].x;
    let a = select(i[0], i[0].xxxx, (types & (1u << 0u)) != 0u);
    let b = select(i[1], i[1].xxxx, (types & (1u << 1u)) != 0u);
    let c = select(i[2], i[2].xxxx, (types & (1u << 2u)) != 0u);
    return min(max(a, b), c);
}
