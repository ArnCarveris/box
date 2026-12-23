// Spot light shadows from the shadow atlas of the scene, read by the forward pass.
#pragma once

#include "shadow.wgsl"

// A tile of the atlas, see box_render_shadow_record_t.
struct ShadowTile {
    // World to shadow clip space of the light
    matrix: mat4x4f,
    // x, y: top left corner of the tile in atlas uv, z: its edge in uv, w: a texel of the atlas
    // in uv
    rect: vec4f,
    // x: near plane, y: far plane, z: world size of a texel per unit of distance along the axis,
    // w: edge of the tile in texels
    params: vec4f,
    // xyz: world position of the light, w: projection, 0 for the matrix of a spot light, 1 for
    // the octahedron of a point light (point_shadow.wgsl)
    light: vec4f,
};

// Tile records at most, BOX_RENDER_SHADOW_TILES.
const SHADOW_TILES: u32 = 64u;

@group(0) @binding(15) var shadow_atlas: texture_depth_2d;
@group(0) @binding(16) var<uniform> shadow_tiles: array<ShadowTile, SHADOW_TILES>;

// Axis of the perspective tile of a light: that of a spot light, or of a light taken through a warp
// the normal of the opening it shines through.
fn spot_shadow_axis(tile: ShadowTile) -> vec3f {
    return vec3f(tile.matrix[0].w, tile.matrix[1].w, tile.matrix[2].w);
}

// Fraction of a spot light with a tile that reaches a position in a medium, without a normal:
// one depth comparison of the tile, no tent filter, for the many lookups of a raymarch.
fn spot_shadow_point(light: Light, world: vec3f) -> f32 {
    let tile = shadow_tiles[light.shadow];
    let along = dot(world - light.position, spot_shadow_axis(tile));
    let near_ = tile.params.x;
    let far_ = tile.params.y;
    if (along <= 0.0 || along >= far_) {
        return 1.0;
    }

    let p = tile.matrix * vec4f(world, 1.0);
    if (p.w <= 0.0) {
        return 1.0;
    }

    let uv = p.xy / p.w * vec2f(0.5, -0.5) + vec2f(0.5);
    if (any(uv < vec2f(0.0)) || any(uv > vec2f(1.0))) {
        return 1.0;
    }

    let depth = clamp(along - view.spot_bias.x * along * tile.params.z, near_, far_);
    let reference = near_ * (far_ - depth) / (depth * (far_ - near_));
    let size = tile.rect.w;
    let tap = clamp(tile.rect.xy + uv * tile.rect.z, tile.rect.xy + vec2f(0.5 * size),
        tile.rect.xy + vec2f(tile.rect.z - 0.5 * size));
    return textureSampleCompareLevel(shadow_atlas, shadow_sampler, tap, reference);
}
