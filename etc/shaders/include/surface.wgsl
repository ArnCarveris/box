#pragma once

#include "terrain.wgsl"

struct SurfaceData {
    p: array<vec4f, 24>,
};

var<private> surface_data: SurfaceData;

// The first record of the surface assets of the mesh of the vertex in surface_assets, which binds
// the page of the mesh pool it is in (VertexIn.draw)
var<private> surface_asset_base: u32;
