// The node that reads the gate of a terrain anchor: the center texel of its texture, the height
// below the modifiers of a layout, 1 where its gate keeps, else 0, and the slope in degrees.

fn box_terrain_anchor(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f,
    t: texture_2d<f32>) -> vec4f {
    let c = (vec2i(textureDimensions(t, 0)) - vec2i(1)) / 2;
    return textureLoad(t, c, 0);
}
