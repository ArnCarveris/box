// The TexCoords node: the coordinates times its scale, on the world plus the offset
// that makes the scale about the origin of the world, its window element

fn box_tex_coords(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, window: u32)
    -> vec4f {
    let v = vec4f(coords.xyz * bitcast<f32>(p[0].x), coords.w);
    if (box_texgraph_stage.domain == 2u) {
        let o = bitcast<vec2f>(box_texgraph_params[window].xy);
        return vec4f(v.xy + o, v.zw);
    }
    return v;
}
