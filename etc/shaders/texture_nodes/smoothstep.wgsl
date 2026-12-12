fn box_tex_smoothstep(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let types = p[0].x;
    let a = select(i[0], i[0].xxxx, (types & (1u << 0u)) != 0u);
    let b = select(i[1], i[1].xxxx, (types & (1u << 1u)) != 0u);
    let c = select(i[2], i[2].xxxx, (types & (1u << 2u)) != 0u);
    let d = c - b;
    let same = d == vec4f(0.0);
    let t = clamp((a - b) / select(d, vec4f(1.0), same), vec4f(0.0), vec4f(1.0));
    let s = t * t * (3.0 - 2.0 * t);
    return select(s, select(vec4f(0.0), vec4f(1.0), a >= b), same);
}
