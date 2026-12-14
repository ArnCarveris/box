// Light cookie of the first directional light of the scene (LightCookie), read by the forward
// pass and the particle draw: a tileable single channel texture that scales the direct light of
// that light, diffuse and specular, together with its shadow.
#pragma once
#include "cloud_shape.wgsl"

@group(0) @binding(17) var cookie_texture: texture_2d<f32>;
@group(0) @binding(18) var cookie_sampler: sampler;

// Smallest ramp of the remap, which makes a softness of 0 a step at the threshold.
const COOKIE_MIN_RAMP: f32 = 1e-5;

// Smallest |dot(n, v)| of the pixel steps on a surface, which keeps them finite at grazing.
const COOKIE_MIN_GRAZING: f32 = 1e-3;

// A world position or step in the plane of the light, along its local X and Y axes.
fn cookie_light_plane(p: vec3f) -> vec2f {
    return vec2f(dot(p, view.cookie_x.xyz), dot(p, view.cookie_y.xyz));
}

// Cookie of the first directional light at a world position, with l the normalized direction
// toward that light and n the geometric normal of the surface, or zero for the isotropic
// footprint of a particle: 1 where it does not apply.
fn light_cookie(world: vec3f, l: vec3f, n: vec3f) -> f32 {
    if (view.cookie_config.x == 0u) {
        return 1.0;
    }

    let plane_projection = view.cookie_config.y != 1u;
    var plane: vec2f;
    var slope = vec2f(0.0);
    if (plane_projection) {
        let height = view.cookie.y;
        if (l.y <= 0.0 || world.y >= height) {
            return 1.0;
        }

        slope = l.xz / l.y;
        plane = world.xz + slope * (height - world.y);
    } else {
        plane = cookie_light_plane(world);
    }

    let uv = (plane + view.cookie_offset.xy) * view.cookie.x;
    var duv_x: vec2f;
    var duv_y: vec2f;
    let orthographic = view.lights.w != 0u;
    if (dot(n, n) == 0.0) {
        var pixel = 2.0 * view.cluster.y * view.viewport.w;
        if (!orthographic) {
            pixel *= length(world - view.camera.xyz);
        }

        duv_x = vec2f(pixel * view.cookie.x, 0.0);
        duv_y = vec2f(0.0, pixel * view.cookie.x);
    } else {
        let right = vec3f(view.view[0].x, view.view[1].x, view.view[2].x);
        let up = vec3f(view.view[0].y, view.view[1].y, view.view[2].y);
        let toward = vec3f(view.view[0].z, view.view[1].z, view.view[2].z);
        var size = 2.0 * view.cluster.xy * view.viewport.zw * view.cookie.x;
        var v = -toward;
        if (!orthographic) {
            size *= max(cluster_view_position(world).z, 0.0);
            v = normalize(world - view.camera.xyz);
        }

        let nv = dot(n, v);
        let d = select(-1.0, 1.0, nv >= 0.0) * max(abs(nv), COOKIE_MIN_GRAZING);
        let along = size * vec2f(dot(n, right), dot(n, up)) / d;
        var pr: vec2f;
        var pu: vec2f;
        var pv: vec2f;
        if (plane_projection) {
            pr = right.xz - slope * right.y;
            pu = up.xz - slope * up.y;
            pv = v.xz - slope * v.y;
        } else {
            pr = cookie_light_plane(right);
            pu = cookie_light_plane(up);
            pv = cookie_light_plane(v);
        }
        duv_x = pr * size.x - pv * along.x;
        duv_y = pu * size.y - pv * along.y;
    }

    if (view.cookie_config.y == 2u) {
        let tile = vec2f(view.cookie_config.zw);
        let t = cloud_value(cookie_texture, cookie_sampler, uv, tile, duv_x, duv_y);
        let h = cloud_height(t, view.cookie.z, view.cookie.w);
        let shade = exp(-CLOUD_TAU * view.cookie_offset.w * h * h / max(l.y, 0.1));
        return mix(1.0, shade, view.cookie_offset.z);
    }

    let t = textureSampleGrad(cookie_texture, cookie_sampler, uv, duv_x, duv_y).r;
    let ramp = max(2.0 * view.cookie.w, COOKIE_MIN_RAMP);
    let lit = saturate((t - view.cookie.z) / ramp + 0.5);
    return mix(1.0, lit, view.cookie_offset.z);
}
