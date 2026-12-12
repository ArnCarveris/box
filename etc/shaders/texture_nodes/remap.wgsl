// The TexRemap node: its input mapped from the from range to the to range, limited to
// it with clamp

fn box_tex_remap(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let types = p[1].y;
    let a = select(i[0], i[0].xxxx, (types & (1u << 0u)) != 0u);
    let range = bitcast<vec4f>(p[0]);
    let d = range.y - range.x;
    var t = select((a - range.x) / d, vec4f(0.0), d == 0.0);
    if (p[1].x != 0u) {
        t = clamp(t, vec4f(0.0), vec4f(1.0));
    }

    return range.z + t * (range.w - range.z);
}
