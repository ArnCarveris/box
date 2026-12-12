// The TexLut node: its texture at column u and row v, from the center of the first
// texel to the center of the last one, clamped

fn box_tex_lut(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f,
    t: texture_2d<f32>) -> vec4f {
    let size = vec2f(textureDimensions(t, 0));
    let uv = clamp(vec2f(i[0].x, i[1].x), vec2f(0.0), vec2f(1.0));
    return box_texgraph_sample(t, (uv * (size - 1.0) + 0.5) / size, false);
}
