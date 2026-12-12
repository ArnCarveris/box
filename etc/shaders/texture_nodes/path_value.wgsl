// The TexPathValue node: a value given at the points of a line, interpolated at the point of the
// line nearest the texel. Parameters (range, blend), then the array header. The array is per
// segment (start, end) and (value at the start, value at the end), relative to the origin of the
// window on the world. Segments whose distances differ by less than blend weigh in as well, so
// the value is continuous inside a bend.

fn box_tex_path_value_at(pos: vec2f, s: vec4f, v: vec4f, d: ptr<function, f32>) -> f32 {
    let pa = pos - s.xy;
    let ba = s.zw - s.xy;
    let h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-12), 0.0, 1.0);
    *d = length(pa - ba * h);
    return mix(v.x, v.y, h);
}

fn box_tex_path_value(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let blend = bitcast<f32>(p[0].y);
    let first = p[1].x;
    let count = p[1].y;
    let pos = coords.xy;
    var best = 1e30;
    var d = 0.0;
    if (count == 0u) {
        return vec4f(0.0);
    }
    for (var k = 0u; k < count; k ++) {
        let s = bitcast<vec4f>(box_texgraph_params[first + 2u * k]);
        let v = bitcast<vec4f>(box_texgraph_params[first + 2u * k + 1u]);
        box_tex_path_value_at(pos, s, v, &d);
        best = min(best, d);
    }
    var sum = 0.0;
    var weight = 0.0;
    for (var k = 0u; k < count; k ++) {
        let s = bitcast<vec4f>(box_texgraph_params[first + 2u * k]);
        let v = bitcast<vec4f>(box_texgraph_params[first + 2u * k + 1u]);
        let value = box_tex_path_value_at(pos, s, v, &d);
        var w = select(0.0, 1.0, d <= best);
        if (blend > 0.0) {
            w = max(1.0 - (d - best) / blend, 0.0);
            w = w * w;
        }
        sum += w * value;
        weight += w;
    }
    return vec4f(sum / max(weight, 1e-12), 0.0, 0.0, 0.0);
}
