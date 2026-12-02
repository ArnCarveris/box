// The TexErosion node.
//
// Every octave is a lattice of jittered points. Each point carries a wave cos(2 pi dot(d, dir))
// of the offset d from it, whose crests run along the slope: dir is the slope turned a quarter.
// The waves of the 16 nearest points are blended by a gaussian of their distance.
//
// An octave also returns the derivative of its wave, and the next octave adds the sum of those,
// turned a quarter, to its direction, so its gullies run into the gullies of the octaves before.
// The lattice wraps on the plane and is shifted by the window on the world, as TexNoise.

// Offset -0.5..0.5 of the point of a lattice cell, x and y wrapped on the plane
fn box_tex_erosion_point(seed: u32, c: vec2i, period: vec2i) -> vec2f {
    var x = bitcast<u32>(c.x);
    var y = bitcast<u32>(c.y);
    if (period.x > 0) {
        x = bitcast<u32>(((c.x % period.x) + period.x) % period.x);
    }
    if (period.y > 0) {
        y = bitcast<u32>(((c.y % period.y) + period.y) % period.y);
    }
    let h = box_texgraph_hash(seed ^ box_texgraph_hash(x ^ box_texgraph_hash(y)));
    return vec2f(box_texgraph_random(h),
        box_texgraph_random(box_texgraph_hash(h ^ 0x9e3779b9u))) - 0.5;
}

// One octave at q in lattice cells: the height of the waves along dir in x and its
// derivative in yz
fn box_tex_erosion_octave(seed: u32, q: vec2f, dir: vec2f, period: vec2i, shift: vec2i)
    -> vec3f {
    let b = floor(q);
    let cell = vec2i(b);
    let f = q - b;
    var sum = vec3f(0.0);
    var weight = 0.0;
    for (var y = -2; y <= 1; y ++) {
        for (var x = -2; x <= 1; x ++) {
            let o = vec2i(x, y);
            let d = f + vec2f(o) - box_tex_erosion_point(seed, cell - o + shift, period);
            let w = exp(-2.0 * dot(d, d));
            let phase = 6.283185307179586 * dot(d, dir);
            sum += vec3f(cos(phase), -sin(phase) * dir) * w;
            weight += w;
        }
    }
    return sum / weight;
}

fn box_tex_erosion(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, window: u32)
    -> vec4f {
    let frequency = bitcast<f32>(p[0].x);
    let octaves = clamp(bitcast<i32>(p[0].y), 1, 8);
    let lacunarity = bitcast<f32>(p[0].z);
    let gain = bitcast<f32>(p[0].w);
    let seed = box_texgraph_hash(p[1].x);
    let scale = bitcast<f32>(p[1].y);
    let branch = bitcast<f32>(p[1].z);
    let plane = box_texgraph_stage.domain == 0u;
    let world = box_texgraph_stage.domain == 2u;
    let size = vec2f(box_texgraph_stage.size);
    let slope = i[1].xy * scale;
    let dir = vec2f(slope.y, -slope.x);
    var h = vec3f(0.0);
    var f = frequency;
    var rel = 1.0;
    var amp = 1.0;
    var norm = 0.0;
    for (var o = 0; o < 8; o ++) {
        if (o >= octaves) {
            break;
        }
        var q = i[0].xy * f;
        var period = vec2i(0);
        var shift = vec2i(0);
        if (plane) {
            let px = select(clamp(i32(floor(f + 0.5)), 1, 4096), 0, f <= 0.0);
            let py = select(clamp(i32(floor(f32(px) * size.y / size.x + 0.5)), 1, 4096), 0,
                px == 0);
            period = vec2i(px, py);
            q = i[0].xy * vec2f(f32(px), f32(py));
        } else if (world) {
            let w = box_texgraph_params[window + u32(o)];
            shift = bitcast<vec2i>(w.xy);
            q += bitcast<vec2f>(w.zw);
        }
        let s = box_texgraph_hash(seed ^ box_texgraph_hash(u32(o) + 0x51ed270bu));
        let bent = dir + vec2f(h.z, -h.y) * branch;
        let waves = length(bent);
        let e = box_tex_erosion_octave(s, q, select(bent, bent / waves, waves > 1.0),
            period, shift);
        h += e * amp * vec3f(1.0, rel, rel);
        norm += amp;
        amp *= gain;
        f *= lacunarity;
        rel *= lacunarity;
    }
    let fade = clamp(2.0 * length(dir), 0.0, 1.0);
    return vec4f(fade * h.x / norm, 0.0, 0.0, 0.0);
}
