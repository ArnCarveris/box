// Checks the hex tiling of etc/shaders/include/hex_tiling.wgsl at a list of points for the
// TerrainVariation tests of test/gpu/render/src/TerrainVariation.c (box_render_gpu_compute).
// A point is its place in repeats, its tiling and its rotation. Per point: the sum and the least
// of the sharpened weights, how far a blend of a smooth periodic texture jumps over a step of
// HP_STEP, the sum of the weights by luminance, then how far the normal each corner turns back
// is from the normal of the height the corner shows on the plane, and the largest turn.
#include "etc/shaders/include/hex_tiling.wgsl"

@group(0) @binding(0) var<storage, read> hp_points: array<vec4f>;
@group(0) @binding(1) var<storage, read_write> hp_results: array<vec4f>;

const HP_STEP: f32 = 0.002;

fn hp_height(u: vec2f) -> f32 {
    return 0.1 * sin(TAU * (u.x + 2.0 * u.y)) + 0.05 * cos(TAU * (2.0 * u.x - u.y));
}

fn hp_slope(u: vec2f) -> vec2f {
    let a = 0.1 * TAU * cos(TAU * (u.x + 2.0 * u.y));
    let b = -0.05 * TAU * sin(TAU * (2.0 * u.x - u.y));
    return vec2f(a + 2.0 * b, 2.0 * a - b);
}

fn hp_blend(p: vec2f, tiling: f32, rotation: f32) -> f32 {
    let t = hex_tiles(p, tiling, rotation);
    return t.w.x * hp_height(t.at[0]) + t.w.y * hp_height(t.at[1]) + t.w.z * hp_height(t.at[2]);
}

// Where the corner of id samples the texture for the point p, and whether p has that corner.
fn hp_corner(p: vec2f, tiling: f32, rotation: f32, id: u32) -> vec3f {
    let t = hex_tiles(p, tiling, rotation);
    for (var k = 0u; k < 3u; k++) {
        if (t.id[k] == id) {
            return vec3f(t.at[k], 1.0);
        }
    }
    return vec3f(0.0);
}

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) gid: vec3u) {
    let i = gid.x;
    if (i >= arrayLength(&hp_points)) {
        return;
    }
    let point = hp_points[i];
    let p = point.xy;
    let t = hex_tiles(p, point.z, point.w);
    let lw = hex_weights(t, vec3f(0.2, 0.5, 0.9));
    let jump = abs(hp_blend(p, point.z, point.w) -
        hp_blend(p + vec2f(HP_STEP, HP_STEP * 0.5), point.z, point.w));
    hp_results[i * 2u] = vec4f(t.w.x + t.w.y + t.w.z, min(t.w.x, min(t.w.y, t.w.z)), jump,
        lw.x + lw.y + lw.z);

    var worst = 0.0;
    var turned = 0.0;
    for (var k = 0u; k < 3u; k++) {
        let e = HP_STEP;
        let xp = hp_corner(p + vec2f(e, 0.0), point.z, point.w, t.id[k]);
        let xm = hp_corner(p - vec2f(e, 0.0), point.z, point.w, t.id[k]);
        let yp = hp_corner(p + vec2f(0.0, e), point.z, point.w, t.id[k]);
        let ym = hp_corner(p - vec2f(0.0, e), point.z, point.w, t.id[k]);
        if (xp.z == 0.0 || xm.z == 0.0 || yp.z == 0.0 || ym.z == 0.0) {
            continue;
        }
        let dx = (hp_height(xp.xy) - hp_height(xm.xy)) / (2.0 * e);
        let dy = (hp_height(yp.xy) - hp_height(ym.xy)) / (2.0 * e);
        let expected = normalize(vec3f(-dx, dy, 1.0));
        let d = hp_slope(t.at[k]);
        let sampled = normalize(vec3f(-d.x, d.y, 1.0));
        let n = normalize(hex_normal(sampled, t.turn[k]));
        worst = max(worst, length(n - expected));
        turned = max(turned, abs(atan2(t.turn[k].y, t.turn[k].x)));
    }
    hp_results[i * 2u + 1u] = vec4f(worst, turned, 0.0, 0.0);
}
