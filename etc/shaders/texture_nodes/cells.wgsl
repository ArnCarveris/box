// The TexCells node: Voronoi cells of jittered lattice points, periodic on the plane,
// 3D on the sphere and of the absolute position on the world, the distance in x and three random
// values of the nearest cell in y, z and w.
//
// On the world the lattice starts at the fraction of the cell of the origin of the window and the
// cells are hashed shifted by that cell: its window elements, with the inverse cell size.
//
// The cells around the texel are searched inner ring first, skipping a cell whose box, which
// holds its point wherever evolve moves it, is farther than the second nearest point found.

fn box_tex_cells_hash(cell: vec3i, seed: u32) -> u32 {
    return box_texgraph_hash(box_texgraph_hash3(bitcast<vec3u>(cell)) ^
        box_texgraph_hash(seed + 0x9e3779b9u));
}

fn box_tex_cells_random(h: u32, k: u32) -> f32 {
    return box_texgraph_random(box_texgraph_hash(h ^ (k * 0x9e3779b9u)));
}

fn box_tex_cells_wave(x: vec3f) -> vec3f {
    return abs(fract(x) * 2.0 - 1.0);
}

fn box_tex_cells_point(h: u32, jitter: f32, evolve: f32) -> vec3f {
    let r = vec3f(box_tex_cells_random(h, 0u), box_tex_cells_random(h, 1u),
        box_tex_cells_random(h, 2u));
    let speed = 0.5 + 0.5 * vec3f(box_tex_cells_random(h, 3u),
        box_tex_cells_random(h, 4u), box_tex_cells_random(h, 5u));
    return 0.5 + jitter * (box_tex_cells_wave(r + evolve * speed) - 0.5);
}

fn box_tex_cells(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, window: u32)
    -> vec4f {
    let count = f32(max(bitcast<i32>(p[0].x), 1));
    let jitter = clamp(bitcast<f32>(p[0].y), 0.0, 1.0);
    let seed = p[0].z;
    let mode = bitcast<i32>(p[0].w);
    let edge = bitcast<f32>(p[1].x);
    let evolve = i[1].x;
    var q = vec3f(0.0);
    var period = vec3i(0);
    var shift = vec3i(0);
    var weight = vec3f(1.0);
    var reach = 2;
    if (box_texgraph_stage.domain == 1u) {
        q = i[0].xyz * sqrt(count / (6.0 * BOX_TEXGRAPH_PI));
    } else if (box_texgraph_stage.domain == 2u) {
        let w = box_texgraph_params[window];
        let inverse = bitcast<f32>(box_texgraph_params[window + 1u].x);
        q = vec3f(i[0].xy * inverse + bitcast<vec2f>(w.zw), 0.0);
        shift = vec3i(bitcast<vec2i>(w.xy), 0);
        weight = vec3f(1.0, 1.0, 0.0);
        reach = 0;
    } else {
        let size = vec2f(box_texgraph_stage.size);
        let gx = clamp(floor(sqrt(count * size.x / size.y) + 0.5), 1.0, 4096.0);
        let gy = clamp(floor(count / gx + 0.5), 1.0, 4096.0);
        let ratio = sqrt((size.x / gx) / (size.y / gy));
        q = vec3f(i[0].xy * vec2f(gx, gy), 0.0);
        period = vec3i(i32(gx), i32(gy), 1);
        weight = vec3f(ratio, 1.0 / ratio, 0.0);
        reach = 0;
    }

    let base = vec3i(floor(q));
    var f1 = 1e30;
    var f2 = 1e30;
    var near = 0u;
    for (var ring = 0; ring < 2; ring ++) {
        for (var z = -reach; z <= reach; z ++) {
            for (var y = -2; y <= 2; y ++) {
                for (var x = -2; x <= 2; x ++) {
                    let o = vec3i(x, y, z);
                    let c = base + o;
                    let gap = max(max(vec3f(c) - q, q - vec3f(c + vec3i(1))),
                        vec3f(0.0)) * weight;
                    let inner = all(abs(o) <= vec3i(1));
                    if (inner != (ring == 0) || dot(gap, gap) >= f2 * f2) {
                        continue;
                    }

                    var cell = c + shift;
                    if (period.x > 0) {
                        cell = ((c % period) + period) % period;
                    }

                    let h = box_tex_cells_hash(cell, seed);
                    let at = box_tex_cells_point(h, jitter, evolve);
                    let d = length((vec3f(c) + at - q) * weight);
                    if (d < f1) {
                        f2 = f1;
                        f1 = d;
                        near = h;
                    } else if (d < f2) {
                        f2 = d;
                    }
                }
            }
        }
    }

    var d = f1;
    if (mode == 1) {
        d = f2;
    } else if (mode == 2) {
        if (edge > 0.0) {
            d = smoothstep(0.0, edge, f2 - f1);
        } else {
            d = select(0.0, 1.0, f2 - f1 > 0.0);
        }
    }

    return vec4f(d, box_tex_cells_random(near, 6u), box_tex_cells_random(near, 7u),
        box_tex_cells_random(near, 8u));
}
