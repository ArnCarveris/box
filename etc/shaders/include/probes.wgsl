// Irradiance probe volume a view samples (group 3), shared by the forward pass and the probe
// debug view (debug_probes.wgsl).
#pragma once
#include "sh.wgsl"

// Grid of the probe volume: probe (x, y, z) sits at origin.xyz + (x, y, z) * origin.w, x
// fastest in the probe buffer. size.w is 0 for the 1x1x1 volume of views that keep the
// hemisphere ambient, 1 when the view samples the probes.
struct Volume {
    origin: vec4f,
    size: vec4u,
};

// Every probe is the ZH3 of the irradiance (Ramamoorthi and Hanrahan) in Sloan's real SH
// basis, VOLUME_PROBE_VECTORS vec4 as zh3_load() of sh.wgsl reads them; cell_valid has a byte
// per cell of the grid, four to a word, whose bit x + 2y + 4z is set when that corner probe
// of the cell is valid: clear inside static geometry. A cell is a probe with a neighbour after
// it on every axis with more than one probe.
// probe_visibility holds an octahedral map per probe of VISIBILITY_SIZE texels on each side,
// each the mean and mean square distance to the surfaces its faces saw in probe spacings, packed
// as two halves (bake_sh.wgsl).
@group(3) @binding(0) var<uniform> volume: Volume;
@group(3) @binding(1) var<storage, read> probes: array<vec4f>;
@group(3) @binding(2) var<storage, read> cell_valid: array<u32>;
@group(3) @binding(3) var<storage, read> probe_visibility: array<u32>;

// vec4 of a portal of a space grid, BOX_RENDER_SPACE_PORTAL.
const SPACE_GRID_PORTAL: u32 = 4u;

// The space grid of a view (bake_space.c): a volume whose grid, probes and portals lie in the
// frame of the mover that carries its space, which rows take a world point into. size.w is 2
// for a space grid, 0 for none. space holds the index of its space in the shading block, its
// portals and the distance they blend over; a portal is its center and the space beyond it, half
// its width along its width, half its height along its height and its unit normal into the space.
struct SpaceVolume {
    origin: vec4f,
    size: vec4u,
    rows: array<vec4f, 3>,
    space: vec4f,
    portals: array<vec4f, 16>,
};

@group(3) @binding(4) var<uniform> space_volume: SpaceVolume;
@group(3) @binding(5) var<storage, read> space_probes: array<vec4f>;
@group(3) @binding(6) var<storage, read> space_cell_valid: array<u32>;
@group(3) @binding(7) var<storage, read> space_probe_visibility: array<u32>;

// vec4 of a probe of the volume, BOX_GPU_VOLUME_PROBE_SIZE bytes
const VOLUME_PROBE_VECTORS: u32 = 4u;

// The ZH3 of a probe of the volume.
fn volume_probe(index: u32) -> Zh3 {
    let at = index * VOLUME_PROBE_VECTORS;
    return zh3_load(probes[at], probes[at + 1u], probes[at + 2u], probes[at + 3u]);
}

// The ZH3 of a probe of the space grid, in the grid frame.
fn space_grid_probe(index: u32) -> Zh3 {
    let at = index * VOLUME_PROBE_VECTORS;
    return zh3_load(space_probes[at], space_probes[at + 1u], space_probes[at + 2u],
        space_probes[at + 3u]);
}

// A world point in the frame of the space grid.
fn space_grid_point(p: vec3f) -> vec3f {
    let q = vec4f(p, 1.0);
    return vec3f(dot(space_volume.rows[0], q), dot(space_volume.rows[1], q),
        dot(space_volume.rows[2], q));
}

// A world direction in the frame of the space grid.
fn space_grid_direction(d: vec3f) -> vec3f {
    return vec3f(dot(space_volume.rows[0].xyz, d), dot(space_volume.rows[1].xyz, d),
        dot(space_volume.rows[2].xyz, d));
}
