#pragma once

const CLOUD_THICKNESS: f32 = 0.35;
const CLOUD_TAU: f32 = 3.0;
const CLOUD_H_MAX: f32 = 1.5;
const CLOUD_SUN_TAU: f32 = 0.5;
const CLOUD_SLAB: f32 = 0.3;
const CLOUD_MIN_RAMP: f32 = 1e-5;

fn cloud_weather(tex: texture_2d<f32>, samp: sampler, uv: vec2f, dx: vec2f, dy: vec2f) -> f32 {
    let weather_m = mat2x2f(vec2f(1.0, 2.0), vec2f(-2.0, 1.0)) * (1.0 / 32.0);
    let size = f32(textureDimensions(tex).x);
    let foot = max(length(weather_m * dx), length(weather_m * dy)) * size;
    let lod = max(log2(max(foot, 1e-6)), 5.0);
    return textureSampleLevel(tex, samp, weather_m * uv, lod).r - 0.5;
}

fn cloud_value(tex: texture_2d<f32>, samp: sampler, uv: vec2f, tile: vec2f, dx: vec2f,
    dy: vec2f) -> f32
{
    return textureSampleGrad(tex, samp, uv, dx, dy).r +
        cloud_weather(tex, samp, uv + tile, dx, dy);
}

fn cloud_height(t: f32, threshold: f32, softness: f32) -> f32 {
    return clamp((t - threshold) / max(2.0 * softness, CLOUD_MIN_RAMP) + 0.5, 0.0, CLOUD_H_MAX);
}
