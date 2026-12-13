// Samples the terrain of the TerrainSample tests of test/gpu/render/src/TerrainSample.c at each
// level with terrain_sample_level: per point and level whether the level has a tile there, drawn
// or resident, and its height on its own grid.
#include "etc/shaders/include/terrain_sample.wgsl"

struct ProbePoint {
    whole: vec2i,
    rest: vec2f,
};

@group(1) @binding(0) var<storage, read> probe_points: array<ProbePoint>;
@group(1) @binding(1) var<storage, read_write> probe_results: array<vec4f>;

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) id: vec3u) {
    let i = id.x;
    if (i >= arrayLength(&probe_points) || i * 3u + 2u >= arrayLength(&probe_results)) {
        return;
    }

    let p = probe_points[i];
    for (var l = 0u; l < 3u; l++) {
        let tile = terrain_sample_level(l, p.whole, p.rest);
        var r = vec4f(0.0);
        if (tile.found) {
            r = vec4f(1.0, f32(tile.level), terrain_sample_triangles(tile.slot, tile.t, 1),
                f32(tile.slot));
        }

        probe_results[i * 3u + l] = r;
    }
}
