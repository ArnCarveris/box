// The TexDistance node, a jump flood in BOX_TEX_DISTANCE_PASSES passes whose textures
// hold the index y * width + x of the nearest seed found, -1 for none.
//
// Pass 0 seeds the texels that have a neighbour across the 0.5 contour. The passes before
// BOX_TEX_DISTANCE_LAST look at the seeds of the texels a step away, halving the step from the
// reach of the range.
//
// The last takes a step of one texel and measures the distance to the contour points of the
// seeds it finds: where the input, interpolated linearly along an edge between the seed and a
// neighbour across the contour, is 0.5. On the world the distances are in meters.

const BOX_TEX_DISTANCE_LAST: u32 = 11u;
const BOX_TEX_DISTANCE_STEP_MAX: u32 = 512u;

fn box_tex_distance_seed(index: f32) -> vec2i {
    let w = box_texgraph_grid().x;
    let k = i32(index);
    return vec2i(k % w, k / w);
}

fn box_tex_distance_dir(pos: vec2f) -> vec3f {
    let ll = box_texgraph_lonlat(pos);
    let pole = 0.5 * BOX_TEXGRAPH_PI;
    return box_texgraph_lonlat_dir(vec2f(ll.x, clamp(ll.y, -pole, pole)));
}

fn box_tex_distance_between(texel: vec2i, pos: vec2f) -> f32 {
    let size = vec2f(box_texgraph_stage.size);
    let c = vec2f(texel) + 0.5;
    if (box_texgraph_stage.domain == 1u) {
        let chord = length(box_tex_distance_dir(pos) - box_tex_distance_dir(c));
        return 2.0 * asin(min(chord * 0.5, 1.0)) * 256.0 / BOX_TEXGRAPH_PI;
    }
    if (box_texgraph_stage.domain == 2u) {
        return length((pos - c) * box_texgraph_stage.world.xy);
    }
    var d = pos - c;
    d -= size * round(d / size);
    return length(d) * 512.0 / size.x;
}

fn box_tex_distance_contour(t: texture_2d<f32>, texel: vec2i, seed: vec2i) -> f32 {
    var dirs = array<vec2i, 4>(vec2i(1, 0), vec2i(-1, 0), vec2i(0, 1), vec2i(0, -1));
    let v = box_texgraph_load_poles(t, seed).x;
    let inside = v >= 0.5;
    var best = 3.4e38;
    for (var k = 0; k < 4; k ++) {
        let n = box_texgraph_load_poles(t, seed + dirs[k]).x;
        if ((n >= 0.5) == inside) {
            continue;
        }
        let f = clamp((v - 0.5) / (v - n), 0.0, 1.0);
        let at = vec2f(seed) + 0.5 + f * vec2f(dirs[k]);
        best = min(best, box_tex_distance_between(texel, at));
    }
    return best;
}

fn box_tex_distance(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, texel: vec2i,
    pass_index: u32, prev: texture_2d<f32>, t0: texture_2d<f32>) -> vec4f {
    let range = max(bitcast<f32>(p[0].x), 0.0);
    let has_input = box_texgraph_has(t0);
    if (pass_index == 0u) {
        if (!has_input) {
            return vec4f(-1.0, 0.0, 0.0, 0.0);
        }
        let inside = box_texgraph_load_poles(t0, texel).x >= 0.5;
        let e = box_texgraph_load_poles(t0, texel + vec2i(1, 0)).x >= 0.5;
        let w = box_texgraph_load_poles(t0, texel - vec2i(1, 0)).x >= 0.5;
        let s = box_texgraph_load_poles(t0, texel + vec2i(0, 1)).x >= 0.5;
        let n = box_texgraph_load_poles(t0, texel - vec2i(0, 1)).x >= 0.5;
        let edge = (e != inside) || (w != inside) || (s != inside) || (n != inside);
        let index = f32(texel.y * box_texgraph_grid().x + texel.x);
        return vec4f(select(-1.0, index, edge), 0.0, 0.0, 0.0);
    }

    let last = pass_index == BOX_TEX_DISTANCE_LAST;
    var stride = 1u;
    if (!last) {
        var reach = range * box_texgraph_unit();
        if (box_texgraph_stage.domain == 1u) {
            let angle = box_texgraph_texel_angle();
            reach *= max(angle.x / angle.y, 1.0);
        }
        var s = 1u;
        while (f32(s) < reach && s < BOX_TEX_DISTANCE_STEP_MAX) {
            s = s * 2u;
        }
        stride = s >> (pass_index - 1u);
        if (stride == 0u) {
            return textureLoad(prev, texel, 0);
        }
    }

    let sy = i32(stride);
    var sx = sy;
    if (box_texgraph_stage.domain == 1u) {
        let angle = box_texgraph_texel_angle();
        let s = cos(box_texgraph_lonlat(vec2f(texel) + 0.5).y) * angle.x / angle.y;
        let turn = box_texgraph_half_turn();
        sx = max(i32(min(round(f32(stride) / max(s, 1e-6)), turn)), 1);
    }

    var best = -1.0;
    var best_d = 3.4e38;
    for (var dy = -1; dy <= 1; dy ++) {
        for (var dx = -1; dx <= 1; dx ++) {
            let index = box_texgraph_load_poles(prev, texel + vec2i(dx * sx, dy * sy)).x;
            if (index < 0.0) {
                continue;
            }
            let seed = box_tex_distance_seed(index);
            var d = 0.0;
            if (last) {
                d = box_tex_distance_contour(t0, texel, seed);
            } else {
                d = box_tex_distance_between(texel, vec2f(seed) + 0.5);
            }
            if (d < best_d) {
                best_d = d;
                best = index;
            }
        }
    }

    if (!last) {
        return vec4f(best, 0.0, 0.0, 0.0);
    }

    var v = i[0].x;
    if (has_input) {
        v = box_texgraph_load_poles(t0, texel).x;
    }
    let side = select(-1.0, 1.0, v >= 0.5);
    if (best < 0.0) {
        return vec4f(side * range, 0.0, 0.0, 0.0);
    }
    return vec4f(side * min(best_d, range), 0.0, 0.0, 0.0);
}
