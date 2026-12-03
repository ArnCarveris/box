// The TexRamp node: the display encoded colors of the keys around the input mixed as
// the CPU function of TexRamp does, decoded to linear; the elements are (position, r, g, b) in 0..1

fn box_tex_ramp_key(at: u32) -> vec4f {
    return bitcast<vec4f>(box_texgraph_params[at]);
}

fn box_tex_ramp(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let base = p[0].x;
    let count = p[0].y;
    let h = i[0].x;
    if (count == 0u) {
        return vec4f(box_texgraph_linear(vec3f(h)), 1.0);
    }
    var a = box_tex_ramp_key(base);
    var b = a;
    var t = 0.0;
    let last = box_tex_ramp_key(base + count - 1u);
    if (h >= last.x) {
        a = last;
        b = last;
    } else if (h > a.x) {
        var k = 0u;
        while (k + 1u < count && box_tex_ramp_key(base + k + 1u).x <= h) {
            k += 1u;
        }
        a = box_tex_ramp_key(base + k);
        b = box_tex_ramp_key(base + k + 1u);
        t = select(1.0, (h - a.x) / (b.x - a.x), b.x > a.x);
    }
    return vec4f(box_texgraph_linear(a.yzw + (b.yzw - a.yzw) * t), 1.0);
}
