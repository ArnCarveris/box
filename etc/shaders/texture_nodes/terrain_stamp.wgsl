// The node of the image of a terrain stamp: the red of its texture at the uv of the texel,
// bilinear, the edge texels beyond it. Parameters (u per meter along x and z, v per meter along x
// and z). The window element is the uv of the origin of the window.

fn box_terrain_stamp(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, window: u32,
    t: texture_2d<f32>) -> vec4f {
    let axes = bitcast<vec4f>(p[0]);
    let o = bitcast<vec2f>(box_texgraph_params[window].xy);
    let uv = o + vec2f(dot(axes.xy, coords.xy), dot(axes.zw, coords.xy));
    return vec4f(box_texgraph_sample(t, uv, false).r, 0.0, 0.0, 0.0);
}
