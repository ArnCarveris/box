fn box_tex_power(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let types = p[0].x;
    let a = select(i[0], i[0].xxxx, (types & (1u << 0u)) != 0u);
    let b = select(i[1], i[1].xxxx, (types & (1u << 1u)) != 0u);
    let r = pow(max(abs(a), vec4f(1e-30)), b);
    let whole = fract(b) == vec4f(0.0);
    let odd = whole & (fract(b * 0.5) != vec4f(0.0));
    let negative = a < vec4f(0.0);
    var v = select(r, -r, negative & odd);
    v = select(v, vec4f(0.0), (negative & !whole) | (a == vec4f(0.0)));
    return select(v, vec4f(1.0), b == vec4f(0.0));
}
