#pragma once

#include "blend.wgsl"

// Group 1 of fs_blend and fs_depth_cutout_blend of mesh.wgsl and of fs_terrain of terrain.wgsl
// besides emissive_map and material_sampler: the albedo (decoded from sRGB), ORM and normal of
// each layer or palette slice as a slice of an array, the mask as stored (the control atlas of a
// terrain), the uniforms (BlendUniforms of blend.wgsl) and the height of each layer in the red of
// a slice, as stored (a one slice placeholder with a contrast of 0 or without height images),
// followed by the maps of the TextureLayers.
@group(1) @binding(5) var blend_albedo: texture_2d_array<f32>;
@group(1) @binding(6) var blend_orm: texture_2d_array<f32>;
@group(1) @binding(7) var blend_normal: texture_2d_array<f32>;
@group(1) @binding(8) var blend_mask: texture_2d<f32>;
@group(1) @binding(9) var<uniform> blending: BlendUniforms;
@group(1) @binding(10) var blend_heights: texture_2d_array<f32>;

