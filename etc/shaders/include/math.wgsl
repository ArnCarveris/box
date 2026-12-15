// Constants and hashes, rotations and phases of the shaders, without bindings.
#pragma once

const PI: f32 = 3.141592653589793;
const TAU: f32 = 6.283185307179586;

// PCG hash of a word (Jarzynski and Olano, "Hash Functions for GPU Rendering").
fn hash_pcg(x: u32) -> u32 {
    let state = x * 747796405u + 2891336453u;
    let word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// The lowbias32 finaliser of a word (Wellons).
fn hash_lowbias32(x: u32) -> u32 {
    var h = x;
    h = (h ^ (h >> 16u)) * 0x7feb352du;
    h = (h ^ (h >> 15u)) * 0x846ca68bu;
    return h ^ (h >> 16u);
}

// Interleaved gradient noise of a pixel position (Jimenez 2014) in [0, 1), which differs between
// neighboring pixels.
fn interleaved_gradient_noise(p: vec2f) -> f32 {
    return fract(52.9829189 * fract(dot(p, vec2f(0.06711056, 0.00583715))));
}

// v turned by the unit quaternion q.
fn quat_rotate(q: vec4f, v: vec3f) -> vec3f {
    let t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

// Henyey-Greenstein phase of an asymmetry g times 4 pi, so isotropic scattering is 1.
fn phase_hg(cos_theta: f32, g: f32) -> f32 {
    let d = max(1.0 + g * g - 2.0 * g * cos_theta, 1e-4);
    return (1.0 - g * g) / (d * sqrt(d));
}
