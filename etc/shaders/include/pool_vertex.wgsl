// The vertex input of a pooled draw: one non indexed draw of the instances of the meshes of a
// page of the mesh pool, which pulls the vertices of each instance from the page. The includer
// defines mesh_vec, the vec4 of the page at an index.
//
// The visible entry of an instance holds its slot, the header of its mesh, the vec4 of the page
// with its first vertex vec4, its first per vertex data vec4 (0xFFFFFFFF without data), its
// first index vec4 and its index count, the surface asset base of its mesh and the owner code of
// its batch. A vertex past the indices of its mesh repeats the first index, so the triangles past
// them have no area.
#pragma once

struct PooledIn {
    @builtin(vertex_index) vertex: u32,
    @location(3) slot: u32,
    @location(9) mesh: u32,
    @location(10) asset: u32,
    @location(11) owner: u32,
};

// The index of the vertex of a pooled vertex in its mesh.
fn pooled_index(p: PooledIn) -> u32 {
    let header = mesh_vec(p.mesh);
    let at = select(0u, p.vertex, p.vertex < header.w);
    return mesh_vec(header.z + at / 4u)[at % 4u];
}

// The vertex input of a pooled vertex as a mesh draw has it.
fn pooled_vertex(p: PooledIn, index: u32) -> VertexIn {
    let header = mesh_vec(p.mesh);
    let a = bitcast<vec4f>(mesh_vec(header.x + index * 2u));
    let b = bitcast<vec4f>(mesh_vec(header.x + index * 2u + 1u));
    var v: VertexIn;
    v.vertex = index;
    v.position = a.xyz;
    v.normal = vec3f(a.w, b.xy);
    v.uv = b.zw;
    v.slot = p.slot;
    v.draw = vec3u(p.asset, 0u, p.owner);
    return v;
}

// The per vertex data of a pooled vertex, zero for a mesh without.
fn pooled_data(p: PooledIn, index: u32) -> VertexData {
    let header = mesh_vec(p.mesh);
    var d: VertexData;
    if (header.y != 0xFFFFFFFFu) {
        let at = header.y + index * 4u;
        d.data0 = bitcast<vec4f>(mesh_vec(at));
        d.data1 = bitcast<vec4f>(mesh_vec(at + 1u));
        d.data2 = bitcast<vec4f>(mesh_vec(at + 2u));
        d.data3 = bitcast<vec4f>(mesh_vec(at + 3u));
    }
    return d;
}
