// The TexNoise node: fbm, ridged or billow gradient noise per channel.
//
// The lattice is four dimensional, with 32 gradients of three components +-1 and one 0. A point
// with w 0 needs only the eight corners at w 0, so without evolve the noise is three dimensional.
//
// At w 0 that noise is the evolved noise, so it continues into it. On the plane x and y wrap
// with the whole number of cells across of each octave. On the world each octave starts at the
// fraction of the cell of the window origin and hashes its corners shifted by that cell.

// Gradient of a corner of the noise lattice dotted with the offset d from it
fn box_tex_noise_grad(h: u32, d: vec4f) -> f32 {
    let s = vec3f(select(1.0, -1.0, (h & 1u) != 0u), select(1.0, -1.0, (h & 2u) != 0u),
        select(1.0, -1.0, (h & 4u) != 0u));
    switch (h >> 3u) & 3u {
        case 0u: { return dot(s, d.yzw); }
        case 1u: { return dot(s, d.xzw); }
        case 2u: { return dot(s, d.xyw); }
        default: { return dot(s, d.xyz); }
    }
}

// Lattice index wrapped into 0..period - 1, as it is without a period
fn box_tex_noise_wrap(i: i32, period: i32) -> u32 {
    if (period <= 0) {
        return bitcast<u32>(i);
    }
    return bitcast<u32>(((i % period) + period) % period);
}

// Hash of a corner of the lattice, x and y wrapped
fn box_tex_noise_hash(seed: u32, c: vec4i, period: vec2i) -> u32 {
    let x = box_tex_noise_wrap(c.x, period.x);
    let y = box_tex_noise_wrap(c.y, period.y);
    return box_texgraph_hash(seed ^ box_texgraph_hash(x ^ box_texgraph_hash(y ^
        box_texgraph_hash(bitcast<u32>(c.z) ^ box_texgraph_hash(bitcast<u32>(c.w))))));
}

// Noise of the eight corners of the cell i at the layer iw, d.w the offset from the
// layer; the corners are hashed shifted by shift in x and y, the cell of the origin of a
// world window
fn box_tex_noise_layer(seed: u32, i: vec3i, f: vec3f, u: vec3f, iw: i32, dw: f32,
    period: vec2i, shift: vec2i) -> f32 {
    var v: array<f32, 8>;
    for (var c = 0; c < 8; c ++) {
        let o = vec3i(c & 1, (c >> 1) & 1, (c >> 2) & 1);
        let h = box_tex_noise_hash(seed, vec4i(i + o + vec3i(shift, 0), iw), period);
        v[c] = box_tex_noise_grad(h, vec4f(f - vec3f(o), dw));
    }
    let y0 = mix(mix(v[0], v[1], u.x), mix(v[2], v[3], u.x), u.y);
    let y1 = mix(mix(v[4], v[5], u.x), mix(v[6], v[7], u.x), u.y);
    return mix(y0, y1, u.z);
}

// Gradient noise at a point, about -1..1, three dimensional where w is 0
fn box_tex_noise_gradient(seed: u32, p: vec4f, period: vec2i, shift: vec2i) -> f32 {
    let b = floor(p.xyz);
    let i = vec3i(b);
    let f = p.xyz - b;
    let u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    if (p.w == 0.0) {
        return box_tex_noise_layer(seed, i, f, u, 0, 0.0, period, shift);
    }
    let bw = floor(p.w);
    let iw = i32(bw);
    let fw = p.w - bw;
    let uw = fw * fw * fw * (fw * (fw * 6.0 - 15.0) + 10.0);
    return mix(box_tex_noise_layer(seed, i, f, u, iw, fw, period, shift),
        box_tex_noise_layer(seed, i, f, u, iw + 1, fw - 1.0, period, shift), uw);
}

// Fractal of the octaves of one channel, 0..1
fn box_tex_noise_fractal(p: array<vec4u, 4>, seed: u32, coords: vec4f, evolve: f32,
    window: u32) -> f32 {
    let frequency = bitcast<f32>(p[0].x);
    let octaves = clamp(bitcast<i32>(p[0].y), 1, 16);
    let lacunarity = bitcast<f32>(p[0].z);
    let gain = bitcast<f32>(p[0].w);
    let fractal = bitcast<i32>(p[1].y);
    let offset = bitcast<f32>(p[1].z);
    let plane = box_texgraph_stage.domain == 0u;
    let world = box_texgraph_stage.domain == 2u;
    let size = vec2f(box_texgraph_stage.size);
    var f = frequency;
    var time = evolve;
    var amp = 1.0;
    var norm = 0.0;
    var sum = 0.0;
    var weight = 1.0;
    for (var o = 0; o < 16; o ++) {
        if (o >= octaves) {
            break;
        }
        var q = coords.xyz * f;
        var period = vec2i(0);
        var shift = vec2i(0);
        if (plane) {
            period = box_texgraph_plane_period(f, size);
            q = coords.xyz * vec3f(vec2f(period), f32(period.x));
        } else if (world) {
            let w = box_texgraph_params[window + u32(o)];
            shift = bitcast<vec2i>(w.xy);
            q = vec3f(q.xy + bitcast<vec2f>(w.zw), q.z);
        }
        let s = box_texgraph_hash(seed ^ box_texgraph_hash(u32(o) + 0x68e31da4u));
        let n = clamp(box_tex_noise_gradient(s, vec4f(q, time), period, shift), -1.0, 1.0);
        switch fractal {
            case 1: {
                var signal = offset - abs(n);
                signal = signal * signal * weight;
                weight = clamp(signal, 0.0, 1.0);
                sum += amp * signal;
            }
            case 2: {
                sum += amp * abs(n);
            }
            default: {
                sum += amp * n;
            }
        }
        norm += amp;
        amp *= gain;
        f *= lacunarity;
        time *= lacunarity;
    }
    let v = sum / norm;
    return clamp(select(v, 0.5 + 0.5 * v, fractal != 1 && fractal != 2), 0.0, 1.0);
}

fn box_tex_noise(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, window: u32)
    -> vec4f {
    let channels = bitcast<i32>(p[1].w);
    if (channels <= 1) {
        let n = box_tex_noise_fractal(p, box_texgraph_hash(p[1].x), i[0], i[1].x, window);
        return vec4f(n, n, n, 1.0);
    }
    var r = vec4f(0.0, 0.0, 0.0, 1.0);
    for (var c = 0; c < 4; c ++) {
        if (c >= channels) {
            break;
        }
        r[c] = box_tex_noise_fractal(p, box_texgraph_hash(p[1].x + u32(c) * 0x9e3779b9u),
            i[0], i[1].x, window);
    }
    return r;
}

fn box_tex_noise_weight(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, window: u32)
    -> vec4f {
    var weight = i[0].x;
    if (p[1].y != 0u) {
        let config = array<vec4u, 4>(
            vec4u(p[0].x, p[1].y, bitcast<u32>(2.0), bitcast<u32>(0.5)),
            vec4u(p[0].y, 0u, bitcast<u32>(1.0), 1u), vec4u(0u), vec4u(0u));
        let n = box_tex_noise_fractal(config, box_texgraph_hash(p[0].y), coords, 0.0, window);
        let edges = bitcast<vec2f>(p[0].zw);
        let d = edges.y - edges.x;
        let t = clamp((n - edges.x) / select(d, 1.0, d == 0.0), 0.0, 1.0);
        let s = t * t * (3.0 - 2.0 * t);
        weight *= select(s, select(0.0, 1.0, n >= edges.x), d == 0.0);
    }
    return vec4f(weight * bitcast<f32>(p[1].x));
}
