// Skinned meshes (Skin of box.animation): the vertices of the bind pose of a mesh, moved by the
// bones of each vertex to the pose of its instance, the same in every pass that places them.
// The includer declares surface_assets and includes surface.wgsl.
//
// The surface assets of a skinned mesh are the bone palettes of the instances (box_skin_palettes),
// written by the CPU every frame: three vectors per bone, the rows of the matrix that moves a
// bind vertex of the bone to the pose. The surface of an instance holds where its palette starts
// (p[1].x) and its bones (p[2].x, below 0 for the bind pose without one, box_draws_skin).
#pragma once
#include "surface.wgsl"

// Surface kind of a skinned mesh (BOX_SKIN_SURFACE)
const SKIN_SURFACE: f32 = 17.0;

// Per vertex data of the vertex being placed, set by the _data entry points (skin_vertex_data);
// without them a skinned mesh stays in its bind pose.
var<private> skin_data: bool = false;
var<private> skin_bones: vec4f = vec4f(0.0);
var<private> skin_weights: vec4f = vec4f(0.0);

// Make the bones (data0) and the weights (data1) of the vertex being placed available to
// skin_vertex.
fn skin_vertex_data(bones: vec4f, weights: vec4f) {
    skin_data = true;
    skin_bones = bones;
    skin_weights = weights;
}

struct SkinVertex {
    position: vec3f,
    normal: vec3f,
};

// A vertex of the bind pose of the instance of surface_data moved to its pose: the matrices of
// the bones of the vertex in the palette of the instance, mixed by their weights.
fn skin_vertex(position: vec3f, normal: vec3f) -> SkinVertex {
    var result = SkinVertex(position, normal);
    let bones = surface_data.p[2].x;
    if (!skin_data || bones < 1.0) {
        return result;
    }
    let first = u32(surface_data.p[1].x);
    var r0 = vec4f(0.0);
    var r1 = vec4f(0.0);
    var r2 = vec4f(0.0);
    for (var i = 0u; i < 4u; i++) {
        let w = skin_weights[i];
        if (w <= 0.0) {
            continue;
        }
        let a = first + u32(min(skin_bones[i], bones - 1.0)) * 3u;
        r0 += surface_assets[a] * w;
        r1 += surface_assets[a + 1u] * w;
        r2 += surface_assets[a + 2u] * w;
    }
    let p = vec4f(position, 1.0);
    result.position = vec3f(dot(r0, p), dot(r1, p), dot(r2, p));
    let n = vec3f(dot(r0.xyz, normal), dot(r1.xyz, normal), dot(r2.xyz, normal));
    result.normal = n / max(length(n), 1e-6);
    return result;
}
