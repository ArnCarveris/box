fn box_tex_dot(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let types = p[0].x;
    let a = select(i[0], i[0].xxxx, (types & (1u << 0u)) != 0u);
    let b = select(i[1], i[1].xxxx, (types & (1u << 1u)) != 0u);
    if ((types & (3u << 4u)) == 0u && (types & 3u) != 0u) {
        return vec4f(a.x * b.x, 0.0, 0.0, 0.0);
    }

    return vec4f(dot(a.xyz, b.xyz), 0.0, 0.0, 0.0);
}
