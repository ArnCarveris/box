// A light of the light buffer, without bindings, so shaders that do not draw a view can include
// it. position is the direction toward a directional light. shadow is the index of the tile record
// of a spot or point light in the shadow atlas of the scene, 0xFFFFFFFF for none. sector is the
// index plus one of the sector of a portal-room scene that holds a point or spot light, 0 for none
// (sectors.wgsl).
#pragma once

struct Light {
    position: vec3f,
    range: f32,
    color: vec3f,
    spot_scale: f32,
    direction: vec3f,
    spot_offset: f32,
    shadow: u32,
    sector: u32,
    pad1: u32,
    pad2: u32,
};
