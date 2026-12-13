#pragma once

#include "terrain.wgsl"

struct SurfaceData {
    p: array<vec4f, 24>,
};

var<private> surface_data: SurfaceData;
