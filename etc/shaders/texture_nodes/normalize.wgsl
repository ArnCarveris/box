fn box_tex_normalize(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let types = p[0].x;
    let a = select(i[0], i[0].xxxx, (types & (1u << 0u)) != 0u);
    if ((types & (1u << 4u)) == 0u && (types & 1u) != 0u) {
        return sign(a);
    }

    let l = length(a.xyz);
    return vec4f(select(a.xyz / l, vec3f(0.0), l == 0.0), a.w);
}
