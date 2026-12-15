// The vertex input of the mesh pipelines and the object position and normal of a vertex of a
// parametric surface, shared by place.wgsl and shadow.wgsl. The includer declares
// surface_assets for skin.wgsl.
#pragma once
#ifndef BOX_NO_SURFACES
#include "skin.wgsl"
#endif

struct VertexIn {
    @builtin(vertex_index) vertex: u32,
    @location(0) position: vec3f,
    @location(1) normal: vec3f,
    @location(2) uv: vec2f,
    @location(3) slot: u32,
};

#ifndef BOX_NO_SURFACES
struct PlacedLocal {
    position: vec3f,
    normal: vec3f,
};

// Object position and normal of a vertex of the surface of surface_data: a Bevel scales its
// height, a terrain tile and a skinned mesh move the vertex, a plain mesh keeps it.
fn place_local(position: vec3f, normal: vec3f) -> PlacedLocal {
    var result = PlacedLocal(position, normal);
    if (surface_data.p[0].x == 7.0) {
        result.position.y *= surface_data.p[1].y;
    } else if (surface_data.p[0].x == TERRAIN_SURFACE) {
        let t = terrain_vertex(position);
        result = PlacedLocal(t.position, t.normal);
    } else if (surface_data.p[0].x == SKIN_SURFACE) {
        let s = skin_vertex(position, normal);
        result = PlacedLocal(s.position, s.normal);
    }
    return result;
}
#endif
