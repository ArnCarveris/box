fn box_tex_length(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let types = p[0].x;
    let a = select(i[0], i[0].xxxx, (types & (1u << 0u)) != 0u);
    if ((types & (1u << 4u)) == 0u && (types & 1u) != 0u) {
        return vec4f(abs(a.x), 0.0, 0.0, 0.0);
    }

    return vec4f(length(a.xyz), 0.0, 0.0, 0.0);
}
