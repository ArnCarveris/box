// The TexSlope node: the length of the differences of its height

fn box_tex_slope(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, texel: vec2i,
    height: texture_2d<f32>) -> vec4f {
    let d = box_texgraph_gradient(height, texel, bitcast<f32>(p[0].x));
    return vec4f(length(d), 0.0, 0.0, 0.0);
}
