// The TexCurve node: box_curve_value of the curve at the input, the input without
// keys; the elements are (time, value, control1, control2) of the span from each key, the
// cubic the twin of curve_cubic in etc/shaders/include/curve.wgsl

fn box_tex_curve_mix(a: f32, b: f32, t: f32) -> f32 {
    return a * (1.0 - t) + b * t;
}

fn box_tex_curve_key(at: u32) -> vec4f {
    return bitcast<vec4f>(box_texgraph_params[at]);
}

fn box_tex_curve(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let base = p[0].x;
    let count = p[0].y;
    let x = i[0].x;
    if (count == 0u) {
        return vec4f(x, 0.0, 0.0, 0.0);
    }
    let first = box_tex_curve_key(base);
    if (count == 1u || !(x > first.x)) {
        return vec4f(first.y, 0.0, 0.0, 0.0);
    }
    let last = box_tex_curve_key(base + count - 1u);
    if (x >= last.x) {
        return vec4f(last.y, 0.0, 0.0, 0.0);
    }
    var k = 0u;
    while (k + 2u < count && box_tex_curve_key(base + k + 1u).x <= x) {
        k += 1u;
    }
    let a = box_tex_curve_key(base + k);
    let b = box_tex_curve_key(base + k + 1u);
    let t = (x - a.x) / (b.x - a.x);
    let m0 = box_tex_curve_mix(a.y, a.z, t);
    let m1 = box_tex_curve_mix(a.z, a.w, t);
    let m2 = box_tex_curve_mix(a.w, b.y, t);
    let n0 = box_tex_curve_mix(m0, m1, t);
    let n1 = box_tex_curve_mix(m1, m2, t);
    return vec4f(box_tex_curve_mix(n0, n1, t), 0.0, 0.0, 0.0);
}
