// Indirect light of the mesh shaders: the ambient of the view, the probe volume (BOX_BAKED),
// the reflection probes (BOX_REFLECTIONS) and the environment (BOX_ENVIRONMENT). The includer
// includes mesh_common.wgsl first.
#pragma once
#include "color.wgsl"

// Indirect light of a fragment, irradiance over pi: in the direction of its normal for the
// diffuse term and in the direction its specular term samples.
struct Indirect {
    diffuse: vec3f,
    specular: vec3f,
};

// Ambient light of the view in a direction: the SH of its environment with BOX_ENVIRONMENT,
// else the hemisphere ambient of its scene; inside a sector of a portal-room scene the ambient of
// the sector (ambient_sector).
fn view_ambient(dir: vec3f) -> vec3f {
    var scene = mix(view.ambient_ground.rgb, view.ambient_sky.rgb, dir.y * 0.5 + 0.5);
#ifdef BOX_ENVIRONMENT
    scene = ambient(dir);
#endif

    return ambient_sector(dir, scene);
}

// Whether the fragment samples the probe volume of the view, which holds the light of the sectors
// in the place of the outdoors.
fn view_samples_volume() -> bool {
#ifdef BOX_BAKED
    return volume.size.w != 0u && sector_shown(0.0);
#else
    return false;
#endif
}

#ifdef BOX_BAKED
// Point of the octahedral map of a direction, in [0, 1] on each axis.
fn octahedral_uv(d: vec3f) -> vec2f {
    var p = d.xy / (abs(d.x) + abs(d.y) + abs(d.z));
    if (d.z < 0.0) {
        p = (1.0 - abs(p.yx)) * select(vec2f(-1.0), vec2f(1.0), p >= vec2f(0.0));
    }

    return p * 0.5 + 0.5;
}

// Distance moments of a texel of the map of a probe. A texel past an edge of the map is the
// texel mirrored across that edge, which the octahedral fold makes its neighbour.
fn visibility_moments(index: u32, x: i32, y: i32) -> vec2f {
    var tx = x;
    var ty = y;
    if (tx < 0 || tx >= VISIBILITY_SIZE) {
        tx = clamp(tx, 0, VISIBILITY_SIZE - 1);
        ty = VISIBILITY_SIZE - 1 - ty;
    }

    if (ty < 0 || ty >= VISIBILITY_SIZE) {
        ty = clamp(ty, 0, VISIBILITY_SIZE - 1);
        tx = VISIBILITY_SIZE - 1 - tx;
    }

    let texels = u32(VISIBILITY_SIZE * VISIBILITY_SIZE);
    return unpack2x16float(probe_visibility[index * texels + u32(tx + ty * VISIBILITY_SIZE)]);
}

// Chance that a probe sees a point, from the offset of the point from the probe: one up to the
// mean distance its faces saw in that direction, then Chebyshev's bound from the variance,
// cubed, as DDGI weighs its probes. The four texels around the point are read directly unless
// one of them lies past an edge of the map.
fn visibility_from(index: u32, offset: vec3f) -> f32 {
    let len = length(offset);
    let dist = len / volume.origin.w;
    let t = octahedral_uv(offset / max(len, 1e-6)) * f32(VISIBILITY_SIZE) - 0.5;
    let i = vec2i(floor(t));
    let f = t - floor(t);
    var m00: vec2f;
    var m10: vec2f;
    var m01: vec2f;
    var m11: vec2f;
    if (all(i >= vec2i(0)) && all(i < vec2i(VISIBILITY_SIZE - 1))) {
        let row = u32(VISIBILITY_SIZE);
        let at = index * row * row + u32(i.x) + u32(i.y) * row;
        m00 = unpack2x16float(probe_visibility[at]);
        m10 = unpack2x16float(probe_visibility[at + 1u]);
        m01 = unpack2x16float(probe_visibility[at + row]);
        m11 = unpack2x16float(probe_visibility[at + row + 1u]);
    } else {
        m00 = visibility_moments(index, i.x, i.y);
        m10 = visibility_moments(index, i.x + 1, i.y);
        m01 = visibility_moments(index, i.x, i.y + 1);
        m11 = visibility_moments(index, i.x + 1, i.y + 1);
    }
    let low = mix(m00, m10, f.x);
    let high = mix(m01, m11, f.x);
    let m = mix(low, high, f.y);
    if (len <= 1e-6 || dist <= m.x) {
        return 1.0;
    }

    let variance = max(m.y - m.x * m.x, VISIBILITY_VARIANCE);
    let delta = dist - m.x;
    let p = variance / (variance + delta * delta);
    return p * p * p;
}

fn volume_reached(n: vec3f, to_probe: vec3f, dist: f32, trilinear: vec3f, valid: u32) -> f32 {
    let dir = select(n, to_probe / max(dist, 1e-4), dist > 1e-4);
    let wrap = (dot(dir, n) + 1.0) * 0.5;
    return trilinear.x * trilinear.y * trilinear.z * (wrap * wrap + 0.2) * f32(valid);
}

fn volume_resolve(sum: vec3f, total: f32, reach: f32, dir: vec3f) -> vec3f {
    if (reach <= 0.0) {
        return view_ambient(dir);
    }

    let fallback = max(VISIBILITY_FALLBACK * reach - total, 0.0);
    let scale = 1.0 / (PI * (total + fallback));
    return max((sum + view_ambient(dir) * (PI * fallback)) * scale, vec3f(0.0));
}

#ifndef BOX_LOBES
// Irradiance blended from the 8 probes around a position: trilinear weights times the wrapped
// cosine toward the probe and the visibility from the probe, as in DDGI. Invalid probes are
// skipped. The ambient makes up the weight the visible probes lack below VISIBILITY_FALLBACK, so
// a surface that sees none of its probes does not take the light of the probes behind it.
fn volume_irradiance(world: vec3f, n: vec3f, spec: vec3f) -> Indirect {
    let size = volume.size.xyz;
    let g = clamp((world - volume.origin.xyz) / volume.origin.w, vec3f(0.0), vec3f(size - 1u));
    let base = min(vec3u(floor(g)), max(size, vec3u(2u)) - 2u);
    let t = clamp(g - vec3f(base), vec3f(0.0), vec3f(1.0));
    let cells = max(size, vec3u(2u)) - 1u;
    let cell = base.x + (base.y + base.z * cells.y) * cells.x;
    let corners = cell_valid[cell >> 2u] >> ((cell & 3u) * 8u);
    let biased = world + n * (VISIBILITY_BIAS * volume.origin.w);
    var diffuse = vec3f(0.0);
    var specular = vec3f(0.0);
    var total = 0.0;
    var reach = 0.0;
    for (var i = 0u; i < 8u; i++) {
        let o = vec3u(i & 1u, (i >> 1u) & 1u, (i >> 2u) & 1u);
        let p = min(base + o, size - 1u);
        let index = p.x + (p.y + p.z * size.y) * size.x;
        let valid = (corners >> i) & 1u;
        let trilinear = select(1.0 - t, t, o == vec3u(1u));
        let position = volume.origin.xyz + vec3f(p) * volume.origin.w;
        let to_probe = position - world;
        let dist = length(to_probe);
        let reached = volume_reached(n, to_probe, dist, trilinear, valid);
        if (reached > 0.0) {
            let w = reached * visibility_from(index, biased - position);
            let e = volume_probe(index);
            diffuse += zh3_irradiance(e, n) * w;
            specular += zh3_irradiance(e, spec) * w;
            total += w;
            reach += reached;
        }
    }

    return Indirect(volume_resolve(diffuse, total, reach, n),
        volume_resolve(specular, total, reach, spec));
}
#endif

// Distance moments of a texel of the map of a probe of the sector grid, as visibility_moments.
fn sector_visibility_moments(index: u32, x: i32, y: i32) -> vec2f {
    var tx = x;
    var ty = y;
    if (tx < 0 || tx >= VISIBILITY_SIZE) {
        tx = clamp(tx, 0, VISIBILITY_SIZE - 1);
        ty = VISIBILITY_SIZE - 1 - ty;
    }

    if (ty < 0 || ty >= VISIBILITY_SIZE) {
        ty = clamp(ty, 0, VISIBILITY_SIZE - 1);
        tx = VISIBILITY_SIZE - 1 - tx;
    }

    let texels = u32(VISIBILITY_SIZE * VISIBILITY_SIZE);
    let texel = index * texels + u32(tx + ty * VISIBILITY_SIZE);
    return unpack2x16float(sector_probe_visibility[texel]);
}

// Chance that a probe of the sector grid sees a point, as visibility_from, from an offset in the
// grid frame, in which its map was captured.
fn sector_visibility_from(index: u32, offset: vec3f) -> f32 {
    let len = length(offset);
    let dist = len / sector_volume.origin.w;
    let t = octahedral_uv(offset / max(len, 1e-6)) * f32(VISIBILITY_SIZE) - 0.5;
    let i = vec2i(floor(t));
    let f = t - floor(t);
    let m00 = sector_visibility_moments(index, i.x, i.y);
    let m10 = sector_visibility_moments(index, i.x + 1, i.y);
    let m01 = sector_visibility_moments(index, i.x, i.y + 1);
    let m11 = sector_visibility_moments(index, i.x + 1, i.y + 1);
    let m = mix(mix(m00, m10, f.x), mix(m01, m11, f.x), f.y);
    if (len <= 1e-6 || dist <= m.x) {
        return 1.0;
    }

    let variance = max(m.y - m.x * m.x, VISIBILITY_VARIANCE);
    let delta = dist - m.x;
    let p = variance / (variance + delta * delta);
    return p * p * p;
}

// Irradiance of the sector grid at a world position, blended from its 8 probes as
// volume_irradiance blends those of the volume, in the frame of the grid: its probes were
// captured along the axes of the mover that carries it.
fn sector_irradiance(world: vec3f, n_world: vec3f, spec_world: vec3f) -> Indirect {
    let at = sector_grid_point(world);
    let n = sector_grid_direction(n_world);
    let spec = sector_grid_direction(spec_world);
    let size = sector_volume.size.xyz;
    let spacing = sector_volume.origin.w;
    let g = clamp((at - sector_volume.origin.xyz) / spacing, vec3f(0.0), vec3f(size - 1u));
    let base = min(vec3u(floor(g)), max(size, vec3u(2u)) - 2u);
    let t = clamp(g - vec3f(base), vec3f(0.0), vec3f(1.0));
    let cells = max(size, vec3u(2u)) - 1u;
    let cell = base.x + (base.y + base.z * cells.y) * cells.x;
    let corners = sector_cell_valid[cell >> 2u] >> ((cell & 3u) * 8u);
    let biased = at + n * (VISIBILITY_BIAS * spacing);
    var diffuse = vec3f(0.0);
    var specular = vec3f(0.0);
    var total = 0.0;
    var reach = 0.0;
    for (var i = 0u; i < 8u; i++) {
        let o = vec3u(i & 1u, (i >> 1u) & 1u, (i >> 2u) & 1u);
        let p = min(base + o, size - 1u);
        let index = p.x + (p.y + p.z * size.y) * size.x;
        let valid = (corners >> i) & 1u;
        let trilinear = select(1.0 - t, t, o == vec3u(1u));
        let position = sector_volume.origin.xyz + vec3f(p) * spacing;
        let to_probe = position - at;
        let dist = length(to_probe);
        let reached = volume_reached(n, to_probe, dist, trilinear, valid);
        if (reached > 0.0) {
            let w = reached * sector_visibility_from(index, biased - position);
            let e = sector_grid_probe(index);
            diffuse += zh3_irradiance(e, n) * w;
            specular += zh3_irradiance(e, spec) * w;
            total += w;
            reach += reached;
        }
    }

    return Indirect(volume_resolve(diffuse, total, reach, n_world),
        volume_resolve(specular, total, reach, spec_world));
}

// Weight of the sector grid at a world position in x, and in y the sector beyond the portal it
// fades across there, -1 for none. The captures of a sector grid (View.reflection.z) take it
// everywhere. A fragment takes it in the sector of the grid, fading over the blend distance from
// one half on the plane of a portal of the sector, inside the opening only: never through a wall.
fn sector_grid_weight(world: vec3f) -> vec2f {
    if (view.reflection.z != 0u) {
        return vec2f(1.0, -1.0);
    }

    if (fragment_sector < 0) {
        return vec2f(0.0, -1.0);
    }

    let p = sector_grid_point(world);
    let blend = max(sector_volume.sector.z, 1e-4);
    let count = min(u32(max(sector_volume.sector.y, 0.0)), 4u);
    for (var k = 0u; k < count; k++) {
        let at = k * SECTOR_GRID_PORTAL;
        let c = sector_volume.portals[at];
        let r = sector_volume.portals[at + 1u].xyz;
        let u = sector_volume.portals[at + 2u].xyz;
        let d = p - c.xyz;
        let s = dot(d, sector_volume.portals[at + 3u].xyz);
        let wide = abs(dot(d, r)) <= dot(r, r) + SECTOR_LOOKUP * length(r);
        let high = abs(dot(d, u)) <= dot(u, u) + SECTOR_LOOKUP * length(u);
        if (abs(s) < blend && wide && high) {
            return vec2f(clamp(0.5 + 0.5 * s / blend, 0.0, 1.0), c.w);
        }
    }

    return vec2f(select(0.0, 1.0, fragment_sector == i32(sector_volume.sector.x)), -1.0);
}

#endif

// Whether the fragments sample the sector grid of the view (bake_sector.c).
fn view_samples_sector() -> bool {
#ifdef BOX_BAKED
    return sector_volume.size.w != 0u;
#else
    return false;
#endif
}

// Ambient light in a direction of a sector of the shading block, as ambient_sector gives it to its
// fragments: that of the scene for the outdoors and a sector that keeps it.
fn sector_ambient_of(dir: vec3f, sector: i32) -> vec3f {
    var scene = mix(view.ambient_ground.rgb, view.ambient_sky.rgb, dir.y * 0.5 + 0.5);
#ifdef BOX_ENVIRONMENT
    scene = ambient(dir);
#endif

    let header = sector_block[0];
    if (sector <= 0 || header.w == 0.0) {
        return scene;
    }

    let record = u32(header.z) + SECTOR_RECORD * u32(sector);
    if (sector_block[record].x < 0.0) {
        return scene;
    }

    return mix(sector_block[record + 3u].rgb, sector_block[record].rgb, dir.y * 0.5 + 0.5);
}

#ifdef BOX_REFLECTIONS
// A world direction or offset in the frame of the boxes of a reflection probe.
fn probe_local(p: ReflectionProbe, v: vec3f) -> vec3f {
    return vec3f(dot(v, p.axes[0].xyz), dot(v, p.axes[1].xyz), dot(v, p.axes[2].xyz));
}

// Weight of a reflection probe at a position: 1 inside its influence box, falling linearly to 0
// over blend toward its faces and 0 outside; a blend of 0 is a hard edge.
fn probe_fade(p: ReflectionProbe, world: vec3f) -> f32 {
    let inside = p.extent - abs(probe_local(p, world - p.center));
    let d = min(min(inside.x, inside.y), inside.z);
    if (p.blend > 0.0) {
        return clamp(d / p.blend, 0.0, 1.0);
    }

    return select(0.0, 1.0, d >= 0.0);
}

// Direction a reflection probe is sampled in for a ray from a position along dir: from the
// capture point toward where the ray leaves the projection box (parallax correction), or dir
// itself when the box has no volume. A position outside the box that looks away from it uses
// the direction from the capture point to the position.
fn probe_direction(p: ReflectionProbe, world: vec3f, dir: vec3f) -> vec3f {
    if (any(p.projection <= vec3f(0.0))) {
        return dir;
    }

    let o = probe_local(p, world - p.center);
    let d = probe_local(p, dir);
    let safe = select(d, vec3f(1e-6), abs(d) < vec3f(1e-6));
    let exit = max((p.projection - o) / safe, (-p.projection - o) / safe);
    let t = max(min(min(exit.x, exit.y), exit.z), 0.0);
    let result = world + dir * t - p.capture;
    return select(dir, result, dot(result, result) > 1e-8);
}

// A world direction in the frame of the cubemap of a reflection probe: its axes for a probe a
// mover carries, whose captures look along them, the world axes for the others.
fn probe_cube_direction(p: ReflectionProbe, d: vec3f) -> vec3f {
    if (p.local == 0u) {
        return d;
    }

    return probe_local(p, d);
}

// Irradiance over pi in a direction from the SH of the cubemap slot of a reflection probe.
fn probe_irradiance(slot: u32, d: vec3f) -> vec3f {
    let at = slot * SH_COEFFICIENTS;
    let e = sh_irradiance(reflection_sh[at].rgb, reflection_sh[at + 1u].rgb,
        reflection_sh[at + 2u].rgb, reflection_sh[at + 3u].rgb, reflection_sh[at + 4u].rgb,
        reflection_sh[at + 5u].rgb, reflection_sh[at + 6u].rgb, reflection_sh[at + 7u].rgb,
        reflection_sh[at + 8u].rgb, d);
    return max(e / PI, vec3f(0.0));
}

// Prefiltered radiance a reflection probe reflects toward a position along the specular
// direction spec at a mip level. For a view that samples baked lighting it is scaled by the
// luminance of the irradiance grid at the position over that of the SH of the probe, both in
// direction spec, within REFLECTION_NORMALIZE_MIN and REFLECTION_NORMALIZE_MAX, so a dim
// alcove inside a bright probe does not reflect its bright light.
fn probe_radiance(p: ReflectionProbe, world: vec3f, spec: vec3f, mip: f32, grid: vec3f) -> vec3f {
    let d = probe_cube_direction(p, probe_direction(p, world, normalize(spec)));
    let radiance = textureSampleLevel(reflection_cubes, reflection_sampler, d, p.slot, mip).rgb;
#ifdef BOX_BAKED
    if (view_samples_volume()) {
        let own = luminance(probe_irradiance(p.slot, probe_cube_direction(p, spec)));
        let scale = luminance(grid) / max(own, 1e-4);
        return radiance * clamp(scale, REFLECTION_NORMALIZE_MIN, REFLECTION_NORMALIZE_MAX);
    }
#endif
    return radiance;
}

// Prefiltered radiance of the scene probe, mixed with its previous capture while that fades out
// after the probe followed the focus to a new place.
fn scene_probe_radiance(p: ReflectionProbe, world: vec3f, spec: vec3f, mip: f32, grid: vec3f)
    -> vec3f {
    let radiance = probe_radiance(p, world, spec, mip, grid);
    if (p.fade <= 0.0) {
        return radiance;
    }

    var old = p;
    old.slot = p.previous;
    return mix(radiance, probe_radiance(old, world, spec, mip, grid), clamp(p.fade, 0.0, 1.0));
}
#endif

#ifdef BOX_ENVIRONMENT
// Prefiltered radiance of the environment of the view along spec, an infinitely distant probe.
// For a view that samples baked lighting it is normalized as probe_radiance normalizes a probe.
fn environment_radiance(spec: vec3f, roughness: f32, grid: vec3f) -> vec3f {
    let mip = roughness * f32(textureNumLevels(environment_cube) - 1u);
    let d = environment_direction(normalize(spec));
    let radiance = textureSampleLevel(environment_cube, reflection_sampler, d, mip).rgb *
        view.environment.x;
#ifdef BOX_BAKED
    if (view_samples_volume()) {
        let own = luminance(environment_irradiance(spec));
        let scale = luminance(grid) / max(own, 1e-4);
        return radiance * clamp(scale, REFLECTION_NORMALIZE_MIN, REFLECTION_NORMALIZE_MAX);
    }
#endif
    return radiance;
}
#endif

// Indirect specular light of the environment of the view (environment_radiance), the fallback
// for a view without one and inside a sector, as a room does not reflect the sky.
fn environment_specular(spec: vec3f, roughness: f32, fallback: vec3f) -> vec3f {
#ifdef BOX_ENVIRONMENT
    if (view.environment.w > 0.0 && !sector_enclosed()) {
        return environment_radiance(spec, roughness, fallback);
    }
#endif
    return fallback;
}

#ifdef BOX_REFLECTIONS
#ifndef BOX_LOBES
// Indirect specular light from the reflection probes of a cluster, in blend order: each one takes
// its fade weight of the weight still left. The scene probe, last in the probe buffer, takes what
// is left, else the environment of the view outside the sectors, else the fallback: inside a sector
// its ambient, as a room does not reflect the sky.
fn reflections(world: vec3f, spec: vec3f, roughness: f32, cluster: u32, fallback: vec3f) -> vec3f {
    let mip = roughness * f32(textureNumLevels(reflection_cubes) - 1u);
    var sum = vec3f(0.0);
    var left = 1.0;
    if (view.grid.w > 0u) {
        let count = clusters[2u + 2u * cluster];
        let listed = cluster_probes(count);
        let first = 1u + 2u * cluster_count() + clusters[1u + 2u * cluster] +
            cluster_lights(count);
        for (var i = 0u; i < listed && left > REFLECTION_EPSILON; i++) {
            let p = reflection_probes[clusters[first + i]];
            let w = probe_fade(p, world) * left * f32(p.ready);
            if (w > 0.0 && sector_shown(p.axes[0].w)) {
                sum += probe_radiance(p, world, spec, mip, fallback) * w;
                left -= w;
            }
        }
    }

    if (left > REFLECTION_EPSILON) {
        let last = view.reflection.x - 1u;
        var rest = fallback;
        if (view.reflection.x > view.grid.w && reflection_probes[last].ready != 0u &&
            sector_shown(reflection_probes[last].axes[0].w))
        {
            rest = scene_probe_radiance(reflection_probes[last], world, spec, mip, fallback);
        } else {
            rest = environment_specular(spec, roughness, fallback);
        }

        sum += rest * left;
    }

    return sum;
}
#endif
#endif

#ifndef BOX_LOBES
// Every texture it reads is read with textureSampleLevel, so it may run in non uniform control
// flow.
fn indirect_light(world: vec3f, n: vec3f, spec: vec3f, roughness: f32, cluster: u32) -> Indirect {
    var e: Indirect;
    e = Indirect(view_ambient(n), view_ambient(spec));
#ifdef BOX_BAKED
    if (view_samples_volume()) {
        e = volume_irradiance(world, n, spec);
    }
#endif

#ifdef BOX_BAKED
    if (view_samples_sector()) {
        let w = sector_grid_weight(world);
        if (w.x > 0.0) {
            let a = sector_irradiance(world, n, spec);
            var rest = e;
            if (w.y >= 0.0 && !view_samples_volume()) {
                rest = Indirect(sector_ambient_of(n, i32(w.y)), sector_ambient_of(spec, i32(w.y)));
            }

            e = Indirect(mix(rest.diffuse, a.diffuse, w.x), mix(rest.specular, a.specular, w.x));
        }
    }
#endif

#ifdef BOX_REFLECTIONS
    if (view.reflection.x > 0u) {
        e.specular = reflections(world, spec, roughness, cluster, e.specular);
    } else {
        e.specular = environment_specular(spec, roughness, e.specular);
    }
#else
    e.specular = environment_specular(spec, roughness, e.specular);
#endif

    return e;
}
#endif

// Cluster of a fragment, read by the lights and the reflection probes of the view.
fn fragment_cluster(world: vec3f) -> u32 {
    var cluster = 0u;
    var clustered = view.lights.y > view.lights.x;
#ifdef BOX_REFLECTIONS
    clustered = clustered || view.grid.w > 0u;
#endif
    if (clustered) {
        cluster = cluster_index(cluster_view_position(world));
    }

    return cluster;
}

// AO term and view depth of a working pixel.
fn gtao_texel(p: vec2i) -> vec2f {
    return unpack2x16float(textureLoad(gtao_image, p, 0).r);
}

// Ambient occlusion of the view at a fragment, from its pixel and world position. At the render
// size the texel of its pixel; at half resolution the bilateral upsample of the working AO
// (BilateralUpsample.esf of Esoterica): bilinear where the 2x2 working depths around the pixel
// match the view depth of the fragment, else along the matching row or column, else the working
// texel of the closest depth.
fn view_occlusion(pos: vec4f, world: vec3f) -> f32 {
    let size = vec2i(textureDimensions(gtao_image));
    if (all(size == vec2i(1))) {
        return gtao_texel(vec2i(0)).x;
    }

    let pixel = vec2i(pos.xy);
    if (all(size == vec2i(view.viewport.xy))) {
        return gtao_texel(pixel).x;
    }

    let depth = -(view.view * vec4f(world, 1.0)).z;
    // Working texel k holds the depth of render pixel 2k.
    let coord = pos.xy * 0.5 - 0.5;
    let base = vec2i(floor(coord));
    let last = size - 1;
    let t00 = gtao_texel(clamp(base, vec2i(0), last));
    let t10 = gtao_texel(clamp(base + vec2i(1, 0), vec2i(0), last));
    let t01 = gtao_texel(clamp(base + vec2i(0, 1), vec2i(0), last));
    let t11 = gtao_texel(clamp(base + vec2i(1, 1), vec2i(0), last));
    let low = vec4f(t01.y, t11.y, t10.y, t00.y);
    let full_offsets = select(vec2f(-0.25), vec2f(0.25), (pixel & vec2i(1)) != vec2i(0));
    let difference = abs(low - depth);
    let threshold = difference / max(depth, 1e-6) < vec4f(0.03);
    var offsets = vec2f(0.0);
    if (all(threshold)) {
    } else if (all(threshold.wz)) {
        offsets = vec2f(0.0, -0.5 + full_offsets.y);
    } else if (all(threshold.xy)) {
        offsets = vec2f(0.0, 0.5 + full_offsets.y);
    } else if (all(threshold.wx)) {
        offsets = vec2f(-0.5 + full_offsets.x, 0.0);
    } else if (all(threshold.zy)) {
        offsets = vec2f(0.5 + full_offsets.x, 0.0);
    } else {
        var smallest = 10000.0;
        var closest = vec2f(0.0);
        if (difference.x < smallest) {
            smallest = difference.x;
            closest = vec2f(-0.5, 0.5);
        }
        if (difference.y < smallest) {
            smallest = difference.y;
            closest = vec2f(0.5, 0.5);
        }
        if (difference.z < smallest) {
            smallest = difference.z;
            closest = vec2f(0.5, -0.5);
        }
        if (difference.w < smallest) {
            closest = vec2f(-0.5, -0.5);
        }
        offsets = full_offsets + closest;
    }

    let f = clamp(fract(coord) + offsets, vec2f(0.0), vec2f(1.0));
    return mix(mix(t00.x, t10.x, f.x), mix(t01.x, t11.x, f.x), f.y);
}

// Specular occlusion from the ambient occlusion (Lagarde, Moving Frostbite to PBR), with a the
// squared perceptual roughness.
fn specular_occlusion(ndv: f32, ao: f32, a: f32) -> f32 {
    return clamp(pow(ndv + ao, exp2(-16.0 * a - 1.0)) - 1.0 + ao, 0.0, 1.0);
}

// Analytic fit of the split sum environment BRDF (Karis), scale and bias of f0.
fn env_brdf(roughness: f32, ndv: f32) -> vec2f {
    let c0 = vec4f(-1.0, -0.0275, -0.572, 0.022);
    let c1 = vec4f(1.0, 0.0425, 1.04, -0.04);
    let r = roughness * c0 + c1;
    let a004 = min(r.x * r.x, exp2(-9.28 * ndv)) * r.x + r.y;
    return vec2f(-1.04, 1.04) * a004 + r.zw;
}

#ifdef BOX_LOBES
struct IndirectLobes {
    diffuse: vec3f,
    specular: vec3f,
    back: vec3f,
    coat: vec3f,
};

#ifdef BOX_BAKED
fn volume_lobes(world: vec3f, n: vec3f, spec: vec3f, back: bool, nc: vec3f, spec_coat: vec3f,
    coat: bool) -> IndirectLobes {
    let size = volume.size.xyz;
    let g = clamp((world - volume.origin.xyz) / volume.origin.w, vec3f(0.0), vec3f(size - 1u));
    let base = min(vec3u(floor(g)), max(size, vec3u(2u)) - 2u);
    let t = clamp(g - vec3f(base), vec3f(0.0), vec3f(1.0));
    let cells = max(size, vec3u(2u)) - 1u;
    let cell = base.x + (base.y + base.z * cells.y) * cells.x;
    let corners = cell_valid[cell >> 2u] >> ((cell & 3u) * 8u);
    let nb = -n;
    let biased = world + n * (VISIBILITY_BIAS * volume.origin.w);
    let biased_back = world + nb * (VISIBILITY_BIAS * volume.origin.w);
    let biased_coat = world + nc * (VISIBILITY_BIAS * volume.origin.w);
    var diffuse = vec3f(0.0);
    var specular = vec3f(0.0);
    var back_diffuse = vec3f(0.0);
    var coat_specular = vec3f(0.0);
    var total = 0.0;
    var reach = 0.0;
    var back_total = 0.0;
    var back_reach = 0.0;
    var coat_total = 0.0;
    var coat_reach = 0.0;
    for (var i = 0u; i < 8u; i++) {
        let o = vec3u(i & 1u, (i >> 1u) & 1u, (i >> 2u) & 1u);
        let p = min(base + o, size - 1u);
        let index = p.x + (p.y + p.z * size.y) * size.x;
        let valid = (corners >> i) & 1u;
        let trilinear = select(1.0 - t, t, o == vec3u(1u));
        let position = volume.origin.xyz + vec3f(p) * volume.origin.w;
        let to_probe = position - world;
        let dist = length(to_probe);
        let reached = volume_reached(n, to_probe, dist, trilinear, valid);
        var reached_back = 0.0;
        if (back) {
            reached_back = volume_reached(nb, to_probe, dist, trilinear, valid);
        }
        var reached_coat = 0.0;
        if (coat) {
            reached_coat = volume_reached(nc, to_probe, dist, trilinear, valid);
        }
        if (reached > 0.0 || reached_back > 0.0 || reached_coat > 0.0) {
            let e = volume_probe(index);
            if (reached > 0.0) {
                let w = reached * visibility_from(index, biased - position);
                diffuse += zh3_irradiance(e, n) * w;
                specular += zh3_irradiance(e, spec) * w;
                total += w;
                reach += reached;
            }
            if (reached_back > 0.0) {
                let w = reached_back * visibility_from(index, biased_back - position);
                back_diffuse += zh3_irradiance(e, nb) * w;
                back_total += w;
                back_reach += reached_back;
            }
            if (reached_coat > 0.0) {
                let w = reached_coat * visibility_from(index, biased_coat - position);
                coat_specular += zh3_irradiance(e, spec_coat) * w;
                coat_total += w;
                coat_reach += reached_coat;
            }
        }
    }

    return IndirectLobes(volume_resolve(diffuse, total, reach, n),
        volume_resolve(specular, total, reach, spec),
        volume_resolve(back_diffuse, back_total, back_reach, nb),
        volume_resolve(coat_specular, coat_total, coat_reach, spec_coat));
}
#endif

#ifdef BOX_REFLECTIONS
struct Reflected {
    base: vec3f,
    coat: vec3f,
};

fn reflections_lobes(world: vec3f, spec: vec3f, roughness: f32, fallback: vec3f, coat: bool,
    spec_coat: vec3f, coat_roughness: f32, coat_fallback: vec3f, cluster: u32) -> Reflected {
    let levels = f32(textureNumLevels(reflection_cubes) - 1u);
    let mip = roughness * levels;
    let mip_coat = coat_roughness * levels;
    var sum = vec3f(0.0);
    var sum_coat = vec3f(0.0);
    var left = 1.0;
    if (view.grid.w > 0u) {
        let count = clusters[2u + 2u * cluster];
        let listed = cluster_probes(count);
        let first = 1u + 2u * cluster_count() + clusters[1u + 2u * cluster] +
            cluster_lights(count);
        for (var i = 0u; i < listed && left > REFLECTION_EPSILON; i++) {
            let p = reflection_probes[clusters[first + i]];
            let w = probe_fade(p, world) * left * f32(p.ready);
            if (w > 0.0 && sector_shown(p.axes[0].w)) {
                sum += probe_radiance(p, world, spec, mip, fallback) * w;
                if (coat) {
                    sum_coat += probe_radiance(p, world, spec_coat, mip_coat, coat_fallback) * w;
                }
                left -= w;
            }
        }
    }

    if (left > REFLECTION_EPSILON) {
        let last = view.reflection.x - 1u;
        var rest = fallback;
        var rest_coat = coat_fallback;
        if (view.reflection.x > view.grid.w && reflection_probes[last].ready != 0u &&
            sector_shown(reflection_probes[last].axes[0].w))
        {
            rest = scene_probe_radiance(reflection_probes[last], world, spec, mip, fallback);
            if (coat) {
                rest_coat = scene_probe_radiance(reflection_probes[last], world, spec_coat,
                    mip_coat, coat_fallback);
            }
        } else {
            rest = environment_specular(spec, roughness, fallback);
            if (coat) {
                rest_coat = environment_specular(spec_coat, coat_roughness, coat_fallback);
            }
        }

        sum += rest * left;
        sum_coat += rest_coat * left;
    }

    return Reflected(sum, sum_coat);
}
#endif

fn indirect_lobes(world: vec3f, n: vec3f, spec: vec3f, roughness: f32, cluster: u32, back: bool,
    nc: vec3f, spec_coat: vec3f, coat_roughness: f32, coat: bool) -> IndirectLobes {
    var e: IndirectLobes;
    e = IndirectLobes(view_ambient(n), view_ambient(spec), view_ambient(-n),
        view_ambient(spec_coat));
#ifdef BOX_BAKED
    if (view_samples_volume()) {
        e = volume_lobes(world, n, spec, back, nc, spec_coat, coat);
    }
#endif

#ifdef BOX_BAKED
    if (view_samples_sector()) {
        let w = sector_grid_weight(world);
        if (w.x > 0.0) {
            var rest = e;
            if (w.y >= 0.0 && !view_samples_volume()) {
                let o = i32(w.y);
                rest = IndirectLobes(sector_ambient_of(n, o), sector_ambient_of(spec, o),
                    sector_ambient_of(-n, o), sector_ambient_of(spec_coat, o));
            }

            let a = sector_irradiance(world, n, spec);
            var a_back = rest.back;
            var a_coat = rest.coat;
            if (back) {
                a_back = sector_irradiance(world, -n, -n).diffuse;
            }

            if (coat) {
                a_coat = sector_irradiance(world, nc, spec_coat).specular;
            }

            e = IndirectLobes(mix(rest.diffuse, a.diffuse, w.x),
                mix(rest.specular, a.specular, w.x), mix(rest.back, a_back, w.x),
                mix(rest.coat, a_coat, w.x));
        }
    }
#endif

#ifdef BOX_REFLECTIONS
    if (view.reflection.x > 0u) {
        let r = reflections_lobes(world, spec, roughness, e.specular, coat, spec_coat,
            coat_roughness, e.coat, cluster);
        e.specular = r.base;
        e.coat = r.coat;
    } else {
        e.specular = environment_specular(spec, roughness, e.specular);
        if (coat) {
            e.coat = environment_specular(spec_coat, coat_roughness, e.coat);
        }
    }
#else
    e.specular = environment_specular(spec, roughness, e.specular);
    if (coat) {
        e.coat = environment_specular(spec_coat, coat_roughness, e.coat);
    }
#endif

    return e;
}
#endif
