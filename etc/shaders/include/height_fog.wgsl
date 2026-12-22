// Exponential height fog: the density falls off exponentially above the base height and the
// optical depth along the ray from the near plane to the pixel is integrated analytically; a
// pixel without geometry integrates to infinity. The fog color is lit by the sun of the scene
// with a Henyey-Greenstein phase that peaks toward the sun, and by its ambient light.
//
// In a view that renders the Atmosphere of its scene a fog that refers to it takes its in scatter
// color from the sky instead: the ambient and the glow toward the main light, which the fog
// pass of atmosphere.wgsl wrote once for the view into a 2x1 image, the glow with the phase of
// the reference, Henyey-Greenstein with g the Mie anisotropy clamped to 0.92 or a broad lobe,
// whichever is larger.
//
// The forward pass applies the fog of the view (view.height_fog): each fragment fogs itself at
// its own depth (height_fog_medium) and the background draw (height_fog.wgsl) fogs the sky. In a
// view with fog volumes the apply draw of the volumes (fog_volume.wgsl) fogs the opaque image and
// the sky after the volumes instead, and only the fragments drawn after it fog themselves. The
// includer declares the View uniform as view.
#pragma once

#include "view.wgsl"
#include "math.wgsl"

// view.height_fog.mode.x: every fragment fogs itself, and the background draw fogs the sky
const HEIGHT_FOG_ALL: u32 = 1u;
// view.height_fog.mode.x: the apply draw of the fog volumes fogs the opaque image and the sky,
// the fragments drawn after it fog themselves
const HEIGHT_FOG_BLENDED: u32 = 2u;

const HEIGHT_FOG_ANISOTROPY: f32 = 0.3;

// Phase of the glow of the sky toward the main light, at most 1 toward it.
fn height_fog_sky_phase(cos_theta: f32, g: f32) -> f32 {
    let d = max(1.0 + g * g - 2.0 * g * cos_theta, 1e-4);
    let x = (1.0 - g) * (1.0 - g) / d;
    let hg = x * sqrt(x);
    let c = clamp(0.5 + 0.5 * cos_theta, 0.0, 1.0);
    let broad = c * c * c;
    return clamp(max(hg, broad), 0.0, 1.0);
}

fn height_fog_optical_depth(hf: HeightFog, origin: vec3f, dir: vec3f, dist: f32, sky: bool)
    -> f32
{
    let f = hf.params.x;
    let base = hf.color.a * exp(clamp(-f * (origin.y - hf.params.y), -80.0, 80.0));
    let k = f * dir.y;
    if (sky) {
        return select(1e9, base / k, k > 1e-5);
    }

    if (abs(k * dist) < 1e-4) {
        return base * dist;
    }

    return base * (1.0 - exp(clamp(-k * dist, -80.0, 80.0))) / k;
}

// In scatter color (rgb) and share of the light it replaces (a) of the fog of the view along a
// ray from a point of the near plane, past its end to the sky when sky.
fn height_fog_ray(origin: vec3f, ray: vec3f, sky: bool) -> vec4f {
    let hf = view.height_fog;
    let dist = length(ray);
    let dir = ray / max(dist, 1e-6);
    let tau = height_fog_optical_depth(hf, origin, dir, dist, sky);
    let factor = min(hf.params.z, 1.0 - exp(-max(tau, 0.0)));
    var inscatter = hf.color.rgb;
    if (hf.atmos.x > 0.5) {
        let ambient = vec3f(unpack2x16float(hf.sky.x), unpack2x16float(hf.sky.y).x);
        let glow = vec3f(unpack2x16float(hf.sky.z), unpack2x16float(hf.sky.w).x);
        inscatter = ambient * hf.atmos.w;
        if (hf.sun.w > 0.5) {
            inscatter += glow * height_fog_sky_phase(dot(dir, hf.sun.xyz), hf.atmos.y) *
                hf.atmos.z;
        }
    } else if (hf.params.w > 0.5) {
        var light = hf.ambient.rgb;
        if (hf.sun.w > 0.5) {
            light += hf.sun_color.rgb * phase_hg(dot(dir, hf.sun.xyz), HEIGHT_FOG_ANISOTROPY);
        }
        inscatter *= light;
    }

    return vec4f(inscatter, factor);
}

// In scatter color (rgb) and share of the light it replaces (a) of the fog of the view at a clip
// depth of a uv of the image, no depth for the sky.
fn height_fog(uv: vec2f, depth: f32) -> vec4f {
    let origin = view_world(uv, 1.0);
    return height_fog_ray(origin, view_world(uv, max(depth, 1e-7)) - origin, depth <= 0.0);
}

// The light scattered toward the camera (rgb) and the transmittance (a) of a medium between a
// fragment and the camera, behind, with the fog of the view in front of it, for a fragment at a
// framebuffer position and world position. A fragment of the opaque image takes no fog in a view
// whose fog volumes apply it (HEIGHT_FOG_BLENDED), nor does any in a view without a fog.
fn height_fog_medium(behind: vec4f, pos: vec4f, world: vec3f, opaque: bool) -> vec4f {
    let mode = view.height_fog.mode.x;
    if (mode == 0u || (opaque && mode != HEIGHT_FOG_ALL)) {
        return behind;
    }

    let origin = view_world(pos.xy * view.viewport.zw, 1.0);
    let f = height_fog_ray(origin, world - origin, false);
    return vec4f(behind.rgb * (1.0 - f.a) + f.rgb * f.a, behind.a * (1.0 - f.a));
}
