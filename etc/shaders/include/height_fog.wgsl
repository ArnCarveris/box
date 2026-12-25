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
// Under a Water (mode.y) the fog is its body: of one density from the eye to the surface at the
// base height, so what is above it fades by the water in between only, and lit as the surface
// lights the body from above, in a room (mode.w) by the light of the room. An eye in a sector that
// looks out into the water (mode.z) is not in it: the body starts where the ray leaves the
// sectors, at the window it is seen through (height_fog_entry). In the image its surface mirrors to
// that eye (mode.y 2) the near plane is the surface, and all behind it is in the body.
//
// The forward pass applies the fog of the view (view.height_fog): each fragment fogs itself at
// its own depth (height_fog_medium) and the background draw (height_fog.wgsl) fogs the sky. In a
// view with fog volumes the apply draw of the volumes (fog_volume.wgsl) fogs the opaque image and
// the sky after the volumes instead, and only the fragments drawn after it fog themselves. The
// includer declares the View uniform as view.
#pragma once

#include "view.wgsl"
#include "math.wgsl"
#include "sectors.wgsl"
#ifndef BOX_NO_ENVIRONMENT
#include "ambient.wgsl"
#endif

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

// Color of the body of the Water the eye is under, in the diffuse light on its surface.
fn height_fog_water() -> vec3f {
    let hf = view.height_fog;
    if (hf.mode.w != 0u) {
        return hf.color.rgb * hf.ambient.rgb;
    }

    let sun = hf.sun_color.rgb * (max(hf.sun.y, 0.0) * hf.sun.w);
    var sky = view.ambient_sky.rgb;
#ifndef BOX_NO_ENVIRONMENT
    sky = ambient(vec3f(0.0, 1.0, 0.0));
#endif
    return hf.color.rgb * (sky + sun);
}

// The water line of a camera half in the water, in shares of the height of the near plane, which is
// the lens: its thickness, and the reach of its three waves together, which lift the line only, so
// a point above it is above the surface too.
const WATER_LINE_WIDTH: f32 = 0.035;
const WATER_LINE_WAVES: vec3f = vec3f(0.045, 0.016, 0.005);

// The world height that stands for that of the near plane on the pane of a window.
const WATER_LINE_WINDOW: f32 = 0.35;

// How far a ray looks through the water that clings to the lens and to the pane of a window: one
// that leaves the water nearer sees none of the air, as the surface is not drawn that near.
const WATER_LINE_FILM: vec2f = vec2f(0.002, 0.03);

// Distance at which the ray to the sky is taken to leave the sectors, past every portal.
const HEIGHT_FOG_ENTRY_FAR: f32 = 1000.0;

// Height of a point of the near plane, or of the window a sector sees the water through, over the
// water line, in shares of its height. The line climbs it in slow waves, whose phases repeat with
// the time of the view (params.x).
fn height_fog_water_line(origin: vec3f) -> f32 {
    let hf = view.height_fog;
    let left = view_world(vec2f(0.0, 0.5), 1.0);
    let right = view_world(vec2f(1.0, 0.5), 1.0);
    var height = distance(view_world(vec2f(0.5, 0.0), 1.0), view_world(vec2f(0.5, 1.0), 1.0));
    var x = dot(origin - left, normalize(right - left)) / height;
    if (hf.mode.z != 0u) {
        let at = sector_carried(origin);
        height = WATER_LINE_WINDOW;
        x = (at.x + at.z) / height;
    }

    let t = hf.params.x * TAU / 60.0;
    let waves = 1.0 + sin(vec3f(2.6, 6.1, 14.3) * x + vec3f(8.0, -13.0, 21.0) * t +
        vec3f(0.6, 2.0, 0.0));
    return (origin.y - hf.params.y) / height - dot(WATER_LINE_WAVES, waves);
}

// The point at which the ray from a point of the near plane to world enters the outdoors: that
// point itself, for an eye in a sector the point of the portal it looks out through.
fn height_fog_entry(origin: vec3f, world: vec3f) -> vec3f {
    if (view.height_fog.mode.z == 0u) {
        return origin;
    }

    if (fragment_sector < 0) {
        sector_outdoors();
    }

    return mix(view.camera.xyz, world, sector_entered(world));
}

// In scatter color (rgb) and share of the light it replaces (a) of the body of the Water the eye
// is under, along a ray that leaves it at the surface. A ray from a point above the water line has
// none, which splits the image of a camera half in the water: what such a ray sees in the water,
// it sees through the surface (mesh.wgsl). Between the two the water that climbs the lens is a
// dark band with a bright rim on its upper edge.
fn height_fog_water_ray(origin: vec3f, dir: vec3f, dist: f32, sky: bool) -> vec4f {
    let hf = view.height_fog;
    if (hf.mode.y == 2u) {
        return vec4f(height_fog_water(), 1.0 - exp(-hf.color.a * dist));
    }

    if (hf.mode.z != 0u && dist < 1e-4) {
        return vec4f(0.0);
    }

    let line = height_fog_water_line(origin);
    let depth = hf.params.y - origin.y;
    var inside = select(dist, 1e9, sky);
    if (line > 0.0) {
        inside = 0.0;
    } else if (dir.y > 1e-6) {
        let film = select(WATER_LINE_FILM.x, WATER_LINE_FILM.y, hf.mode.z != 0u);
        inside = select(1e9, min(inside, depth / dir.y), depth > film * dir.y);
    }

    let body = height_fog_water();
    let edge = line / WATER_LINE_WIDTH;
    let band = smoothstep(-1.0, -0.35, edge) * (1.0 - smoothstep(0.0, 0.12, edge));
    let rim = 0.5 * smoothstep(0.0, 0.12, edge) * (1.0 - smoothstep(0.12, 0.4, edge));
    let share = max(band, rim);
    let fog = 1.0 - exp(-hf.color.a * inside);
    let lens = body * select(0.1, 3.0, rim > band);
    let a = fog + (1.0 - fog) * share;
    return vec4f(mix(body * fog, lens, share) / max(a, 1e-6), a);
}

// In scatter color (rgb) and share of the light it replaces (a) of the fog of the view along a
// ray from a point of the near plane, past its end to the sky when sky.
fn height_fog_ray(origin: vec3f, ray: vec3f, sky: bool) -> vec4f {
    let hf = view.height_fog;
    let dist = length(ray);
    let dir = ray / max(dist, 1e-6);
    if (hf.mode.y != 0u) {
        return height_fog_water_ray(origin, dir, dist, sky);
    }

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
    let near = view_world(uv, 1.0);
    let world = view_world(uv, max(depth, 1e-7));
    let origin = height_fog_entry(near, select(world,
        near + normalize(world - near) * HEIGHT_FOG_ENTRY_FAR, depth <= 0.0));
    return height_fog_ray(origin, world - origin, depth <= 0.0);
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

    let origin = height_fog_entry(view_world(pos.xy * view.viewport.zw, 1.0), world);
    let f = height_fog_ray(origin, world - origin, false);
    return vec4f(behind.rgb * (1.0 - f.a) + f.rgb * f.a, behind.a * (1.0 - f.a));
}
