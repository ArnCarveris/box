// The background draws of the fogs of a view: fullscreen triangles at the clear depth after the
// sky and the stars, which pass only where no geometry was drawn and cover the image with the fog
// of a ray that never ends, their alpha raised by the share the fog replaces. First that of the
// sectors the sky is seen through (sectors.wgsl), then the height fog (include/height_fog.wgsl).
#include "include/fullscreen.wgsl"
#include "include/lights.wgsl"
#include "include/sectors.wgsl"
#include "include/height_fog.wgsl"

// Distance at which the sky is looked up in the sectors, past every portal.
const SKY_FAR: f32 = 1e4;

@group(0) @binding(0) var<uniform> view: View;

@fragment
fn fs(in: FullscreenOut) -> @location(0) vec4f {
    let f = height_fog(in.pos.xy * view.viewport.zw, 0.0);
    return vec4f(f.rgb * f.a, f.a);
}

struct SectorOut {
    @builtin(position) pos: vec4f,
    @location(0) uv: vec2f,
    @location(1) @interpolate(flat) sector: u32,
};

// The instance is the index of the sector that shows the sky: 0 for the outdoors, else one apart.
@vertex
fn sector_vs(@builtin(vertex_index) i: u32, @builtin(instance_index) sector: u32) -> SectorOut {
    let o = fullscreen(i);
    return SectorOut(o.pos, o.uv, sector);
}

// The air of the sectors in front of the one that shows the sky; that one's own is left out, a
// ray that never ends would drown its sky.
@fragment
fn sector_fs(in: SectorOut) -> @location(0) vec4f {
    if (in.sector == 0u) {
        sector_outdoors();
    } else {
        sector_fragment(vec3f(0.0), vec3f(0.0), in.sector + 1u);
    }

    let eye = view.camera.xyz;
    let ray = normalize(view_world(in.uv, 1e-7) - eye);
    let f = sector_fog_before(eye + ray * SKY_FAR, vec4f(0.0));
    return vec4f(f.rgb, 1.0 - f.w);
}
