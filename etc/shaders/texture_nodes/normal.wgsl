// The TexNormal node: the normal of the differences of its height in the UV frame of
// the domain, encoded as GenNormal stores it

fn box_tex_normal(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, texel: vec2i,
    height: texture_2d<f32>) -> vec4f {
    let d = box_texgraph_gradient(height, texel, bitcast<f32>(p[0].x))
        * box_texgraph_normal_scale(texel);
    let n = vec3f(-d.x, d.y, 1.0) * inverseSqrt(dot(d, d) + 1.0);
    return vec4f(0.5 + 0.5 * n, 1.0);
}
