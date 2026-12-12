// The TexCenter node: on the world the coordinates plus the origin of the window less
// the point, its window element, else the coordinates

fn box_tex_center(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, window: u32)
    -> vec4f {
    if (box_texgraph_stage.domain == 2u) {
        let o = bitcast<vec2f>(box_texgraph_params[window].xy);
        return vec4f(coords.xy + o, 0.0, 0.0);
    }
    return coords;
}
