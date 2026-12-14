// Light cookie of the first directional light of the scene (LightCookie), read by the forward
// pass, the grass, the particle draw and the fog volumes: a tileable single channel texture that
// scales the direct light of that light, diffuse and specular, together with its shadow. The
// cookie of a CloudLayer is the optical depth of its clouds, baked with its mips into a window
// of the layer around the camera (cloud_cookie.wgsl, gpu_cookie.c) that repeats over the
// texture coordinates the view gives it; the light through it follows from the depth along the
// light.
//
// The texture is filtered over the footprint of a pixel: the world steps of the pixel, which a
// fragment stage takes from the derivatives of its world position (cookie_fragment) in uniform
// control flow before it lights, and the draws without a surface from the size of a pixel at
// their distance (cookie_pixel), mapped into the texture as the projection maps positions.
#pragma once
#include "cloud_shape.wgsl"

@group(0) @binding(17) var cookie_texture: texture_2d<f32>;
@group(0) @binding(18) var cookie_sampler: sampler;

// Smallest ramp of the remap, which makes a softness of 0 a step at the threshold.
const COOKIE_MIN_RAMP: f32 = 1e-5;

// World steps of a pixel along the x and y of the image at the point being lit.
var<private> cookie_dx: vec3f;
var<private> cookie_dy: vec3f;

// Take the steps of the pixels of a fragment at a world position from its derivatives.
fn cookie_fragment(world: vec3f) {
    cookie_dx = dpdx(world);
    cookie_dy = dpdy(world);
}

// Take the steps of a pixel at a world position without a surface: the size of a pixel at its
// distance along the axes of the camera.
fn cookie_pixel(world: vec3f) {
    var pixel = 2.0 * view.cluster.y * view.viewport.w;
    if (view.lights.w == 0u) {
        pixel *= length(world - view.camera.xyz);
    }

    cookie_dx = vec3f(view.view[0].x, view.view[1].x, view.view[2].x) * pixel;
    cookie_dy = vec3f(view.view[0].y, view.view[1].y, view.view[2].y) * pixel;
}

// A world position or step in the plane of the light, along its local X and Y axes.
fn cookie_light_plane(p: vec3f) -> vec2f {
    return vec2f(dot(p, view.cookie_x.xyz), dot(p, view.cookie_y.xyz));
}

// Cookie of the first directional light at a world position, with l the normalized direction
// toward that light: 1 where it does not apply.
fn light_cookie(world: vec3f, l: vec3f) -> f32 {
    if (view.cookie_config.x == 0u) {
        return 1.0;
    }

    var plane: vec2f;
    var dx: vec2f;
    var dy: vec2f;
    if (view.cookie_config.y != 1u) {
        let height = view.cookie.y;
        if (l.y <= 0.0 || world.y >= height) {
            return 1.0;
        }

        let slope = l.xz / l.y;
        plane = world.xz + slope * (height - world.y);
        dx = cookie_dx.xz - slope * cookie_dx.y;
        dy = cookie_dy.xz - slope * cookie_dy.y;
    } else {
        plane = cookie_light_plane(world);
        dx = cookie_light_plane(cookie_dx);
        dy = cookie_light_plane(cookie_dy);
    }

    let k = view.cookie.x;
    let t = textureSampleGrad(cookie_texture, cookie_sampler, (plane + view.cookie_offset.xy) * k,
        dx * k, dy * k);
    var lit: f32;
    if (view.cookie_config.y == 2u) {
        let depth = (t.x + t.y / 255.0) * CLOUD_TAU * CLOUD_H_MAX * CLOUD_H_MAX;
        lit = exp(-depth * view.cookie_offset.w / max(l.y, 0.1));
    } else {
        let ramp = max(2.0 * view.cookie.w, COOKIE_MIN_RAMP);
        lit = saturate((t.x - view.cookie.z) / ramp + 0.5);
    }

    return mix(1.0, lit, view.cookie_offset.z);
}
