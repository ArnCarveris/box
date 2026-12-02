// The TexGradient node: the differences of its height as a vector in the space of the
// coordinates, uphill. box_texgraph_gradient gives (east - west, south - north): on the plane
// that is u right and v down, on the sphere the tangent east * x - north * y.

fn box_tex_gradient(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, texel: vec2i,
    height: texture_2d<f32>) -> vec4f {
    let d = box_texgraph_gradient(height, texel, bitcast<f32>(p[0].x));
    if (box_texgraph_stage.domain != 1u) {
        return vec4f(d, 0.0, 0.0);
    }

    let frame = box_texgraph_sphere_frame(texel);
    return vec4f(frame[1] * d.x - frame[2] * d.y, 0.0);
}
