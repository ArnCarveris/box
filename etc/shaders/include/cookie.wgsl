// Light cookie of the first directional light of the scene (LightCookie), read by the forward
// pass, the grass, the particle draw and the fog volumes: a tileable single channel texture that
// scales the direct light of that light, diffuse and specular, together with its shadow. The
// cookie of a CloudLayer is the optical depth of its clouds, baked with its mips into windows of
// the layer that hold what the view sees (cloud_cookie.wgsl, gpu_cookie.c), the layers of an
// array; the light through it follows from the depth along the light. A view reads one window,
// or windows from fine to coarse when one cannot hold what it sees at the resolution of the
// shape, each point from the finest that holds it.
//
// A fragment stage takes the cookie at its fragment once, before it lights and in uniform control
// flow (cookie_fragment), filtered over the footprint of the pixel by the implicit derivatives of
// the sample, and its direct light reads it (fragment_cookie). The cookie at another point
// (light_cookie) is filtered over the world steps of a pixel: those of the fragment, or for the
// draws without a surface the size of a pixel at their distance (cookie_pixel).
#pragma once
#include "cloud_shape.wgsl"

@group(0) @binding(17) var cookie_texture: texture_2d_array<f32>;
@group(0) @binding(18) var cookie_sampler: sampler;

// Smallest ramp of the remap, which makes a softness of 0 a step at the threshold.
const COOKIE_MIN_RAMP: f32 = 1e-5;

// Share of a window of the clouds along its edges a point must be inside by to be read from it,
// the BOX_GPU_COOKIE_MARGIN texels of its 2048 that its filter reads around the point.
const COOKIE_WINDOW_MARGIN: f32 = 32.0 / 2048.0;

// World steps of a pixel along the x and y of the image at the point being lit.
var<private> cookie_dx: vec3f;
var<private> cookie_dy: vec3f;

// The cookie at the fragment being lit, 1 where it does not apply.
var<private> cookie_lit: f32 = 1.0;

// A world position or step in the plane of the light, along its local X and Y axes.
fn cookie_light_plane(p: vec3f) -> vec2f {
    return vec2f(dot(p, view.cookie_x.xyz), dot(p, view.cookie_y.xyz));
}

// A world position or step projected along l onto the plane of the Plane projection, or into the
// plane of the light for the Light projection, in world units.
fn cookie_project(p: vec3f, l: vec3f) -> vec2f {
    if (view.cookie_config.y == 1u) {
        return cookie_light_plane(p);
    }

    return p.xz - l.xz / l.y * p.y;
}

// Whether the cookie applies at a world position for l: the Plane projection only below its plane
// with the light above the horizon.
fn cookie_applies(world: vec3f, l: vec3f) -> bool {
    return view.cookie_config.y == 1u || (l.y > 0.0 && world.y < view.cookie.y);
}

// Texture coordinate of the cookie at a world position for l.
fn cookie_uv(world: vec3f, l: vec3f) -> vec2f {
    var plane = cookie_project(world, l);
    if (view.cookie_config.y != 1u) {
        plane += l.xz / l.y * view.cookie.y;
    }

    return (plane + view.cookie_offset.xy) * view.cookie.x;
}

// The cookie from a texel of its texture for l.
fn cookie_of(t: vec4f, l: vec3f) -> f32 {
    var lit: f32;
    if (view.cookie_config.y == 2u) {
        let depth = t.x * CLOUD_TAU * CLOUD_H_MAX * CLOUD_H_MAX;
        lit = exp(-depth * view.cookie_offset.w / max(l.y, 0.1));
    } else {
        let ramp = max(2.0 * view.cookie.w, COOKIE_MIN_RAMP);
        lit = saturate((t.x - view.cookie.z) / ramp + 0.5);
    }

    return mix(1.0, lit, view.cookie_offset.z);
}

// The texel of the cookie at a texture coordinate, filtered over its steps along x and y of the
// image: from the finest window of the clouds that holds it.
fn cookie_texel(uv: vec2f, dx: vec2f, dy: vec2f) -> vec4f {
    let count = max(view.cookie_config.w, 1u);
    var i = 0u;
    var code = 0u;
    var at = uv;
    var scale = 1.0;
    loop {
        code = (view.cookie_config.z >> (8u * i)) & 0xffu;
        scale = exp2(-f32(code >> 4u));
        let level = view.cookie_levels[i];
        let inside = uv * scale + level.zw;
        at = uv * scale + level.xy;
        if (i + 1u >= count || (all(inside >= vec2f(COOKIE_WINDOW_MARGIN)) &&
            all(inside <= vec2f(1.0 - COOKIE_WINDOW_MARGIN))))
        {
            break;
        }

        i++;
    }

    return textureSampleGrad(cookie_texture, cookie_sampler, at, code & 0xfu, dx * scale,
        dy * scale);
}

// Take the cookie of the fragment at a world position and the steps of its pixel, with a single
// window filtered by the implicit derivatives of its sample.
fn cookie_fragment(world: vec3f) {
    cookie_dx = dpdx(world);
    cookie_dy = dpdy(world);
    cookie_lit = 1.0;
    if (view.cookie_config.x != 0u && view.lights.x > 0u) {
        let l = normalize(lights[0].position);
        let uv = cookie_uv(world, l);
        var t: vec4f;
        if (view.cookie_config.w <= 1u) {
            t = textureSample(cookie_texture, cookie_sampler, uv, view.cookie_config.z & 0xfu);
        } else {
            let k = view.cookie.x;
            t = cookie_texel(uv, cookie_project(cookie_dx, l) * k,
                cookie_project(cookie_dy, l) * k);
        }

        cookie_lit = select(1.0, cookie_of(t, l), cookie_applies(world, l));
    }
}

// The cookie of the fragment cookie_fragment took.
fn fragment_cookie() -> f32 {
    return cookie_lit;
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

// Cookie of the first directional light at a world position, with l the normalized direction
// toward that light, filtered over the steps of the pixel: 1 where it does not apply.
fn light_cookie(world: vec3f, l: vec3f) -> f32 {
    var result = 1.0;
    if (view.cookie_config.x != 0u && cookie_applies(world, l)) {
        let k = view.cookie.x;
        let t = cookie_texel(cookie_uv(world, l), cookie_project(cookie_dx, l) * k,
            cookie_project(cookie_dy, l) * k);
        result = cookie_of(t, l);
    }

    return result;
}
