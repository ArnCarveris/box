// The TexTransform node: its coordinates scaled and rotated about the centre of the
// domain, then translated. A rotation by a multiple of 90 degrees is exact, so the plane tiles.
//
// On the world the transform of the origin of the window minus that origin is added: its window
// element, so the transform is about the origin of the world

fn box_tex_transform(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, window: u32)
    -> vec4f {
    let c = i[0];
    let axis = bitcast<vec3f>(p[0].xyz);
    let translate = bitcast<vec3f>(p[1].xyz);
    let scale = bitcast<vec3f>(p[2].xyz);
    let deg = i[1].x;
    let quarter = round(deg / 90.0);
    let k = ((i32(quarter) % 4) + 4) % 4;
    let exact = select(select(select(vec2f(0.0, -1.0), vec2f(-1.0, 0.0), k == 2),
        vec2f(0.0, 1.0), k == 1), vec2f(1.0, 0.0), k == 0);
    let angle = radians(deg);
    let cs = select(vec2f(cos(angle), sin(angle)), exact,
        abs(deg / 90.0 - quarter) < 1e-6);
    if (box_texgraph_stage.domain == 2u) {
        let d = c.xy * scale.xy;
        let r = vec2f(cs.x * d.x - cs.y * d.y, cs.y * d.x + cs.x * d.y);
        let o = bitcast<vec2f>(box_texgraph_params[window].xy);
        return vec4f(r + o + translate.xy, c.z * scale.z + translate.z, c.w);
    }
    if (box_texgraph_stage.domain == 1u) {
        let len = length(axis);
        let n = select(vec3f(0.0, 1.0, 0.0), axis / max(len, 1e-6), len > 1e-6);
        let v = c.xyz * scale;
        let r = v * cs.x + cross(n, v) * cs.y + n * dot(n, v) * (1.0 - cs.x);
        return vec4f(r + translate, c.w);
    }
    let d = (c.xy - vec2f(0.5)) * scale.xy;
    let r = vec2f(cs.x * d.x - cs.y * d.y, cs.y * d.x + cs.x * d.y);
    return vec4f(r + vec2f(0.5) + translate.xy, c.z * scale.z + translate.z, c.w);
}
