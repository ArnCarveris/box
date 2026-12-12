// The TexTransmittance node: exp(-absorption * optical depth) along the path from the
// texel toward the source, lengths in texels of a 512 wide image (2 pi / 512 rad on the sphere).
//
// The density is read between texels at the midpoints of steps equal parts of the path, or at
// a hash of the texel within each part when the path is longer than steps texels.
//
// On the plane the path is the straight segment to the uv of the source, wrapped. On the
// sphere it is the great circle arc to its direction, through the nearest pole from the
// opposite direction, where every arc reaches it.

const BOX_TEX_TRANSMITTANCE_STEPS: i32 = 256;
const BOX_TEX_TRANSMITTANCE_EPSILON: f32 = 1e-6;

// Position in texels of a direction of the sphere, longitude 0 at the poles where it has
// none
fn box_tex_transmittance_position(d: vec3f) -> vec2f {
    if (d.x * d.x + d.z * d.z < 1e-12) {
        let lat = select(0.5, -0.5, d.y > 0.0) * BOX_TEXGRAPH_PI;
        return box_texgraph_lonlat_position(vec2f(BOX_TEXGRAPH_PI, lat));
    }
    return box_texgraph_sphere_position(d);
}

fn box_tex_transmittance(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f,
    texel: vec2i, t0: texture_2d<f32>) -> vec4f {
    let absorption = max(bitcast<f32>(p[0].w), 0.0);
    if (!(absorption > 0.0)) {
        return vec4f(1.0, 0.0, 0.0, 0.0);
    }
    let has = box_texgraph_has(t0);
    if (!has && !(i[0].x != 0.0)) {
        return vec4f(1.0, 0.0, 0.0, 0.0);
    }
    let light = bitcast<vec3f>(p[0].xyz);
    let range = bitcast<f32>(p[1].x);
    let steps = clamp(bitcast<i32>(p[1].y), 1, BOX_TEX_TRANSMITTANCE_STEPS);
    let size = vec2f(box_texgraph_stage.size);
    let sphere = box_texgraph_stage.domain == 1u;

    // Path in texels of the image and its direction: a texel offset on the plane, the unit
    // tangent of the arc on the sphere
    var d = vec3f(0.0);
    var t = vec3f(0.0);
    let start = vec2f(texel) + 0.5;
    var dir = vec2f(0.0);
    var texels = 0.0;
    if (sphere) {
        d = coords.xyz;
        let len = length(light);
        if (!(len > BOX_TEX_TRANSMITTANCE_EPSILON)) {
            return vec4f(1.0, 0.0, 0.0, 0.0);
        }
        let l = light / len;
        let c = clamp(dot(d, l), -1.0, 1.0);
        t = l - d * c;
        var tl = length(t);
        if (tl <= BOX_TEX_TRANSMITTANCE_EPSILON) {
            if (c > 0.0) {
                return vec4f(1.0, 0.0, 0.0, 0.0);
            }
            t = vec3f(0.0, 1.0, 0.0) - d * d.y;
            if (d.y < 0.0) {
                t = -t;
            }
            tl = length(t);
            if (tl <= BOX_TEX_TRANSMITTANCE_EPSILON) {
                t = vec3f(1.0, 0.0, 0.0);
                tl = 1.0;
            }
        }
        t = t / tl;
        texels = atan2(length(cross(d, l)), c) / box_texgraph_texel_angle().x;
    } else {
        let delta = light.xy * size - start;
        texels = length(delta);
        if (texels > 0.0) {
            dir = delta / texels;
        }
    }
    let scale = box_texgraph_unit();
    if (range > 0.0) {
        texels = min(texels, range * scale);
    }
    if (!(texels > 0.0)) {
        return vec4f(1.0, 0.0, 0.0, 0.0);
    }

    let part = texels / f32(steps);
    var offset = 0.5;
    if (texels > f32(steps)) {
        offset = box_texgraph_random(box_texgraph_hash2(bitcast<vec2u>(texel)));
    }
    var sum = 0.0;
    if (!has) {
        sum = i[0].x * f32(steps);
    } else {
        let angle = box_texgraph_texel_angle().x;
        for (var k = 0; k < BOX_TEX_TRANSMITTANCE_STEPS; k ++) {
            if (k >= steps) {
                break;
            }
            let s = (f32(k) + offset) * part;
            var pos = start + dir * s;
            if (sphere) {
                let a = s * angle;
                pos = box_tex_transmittance_position(d * cos(a) + t * sin(a));
            }
            sum += box_texgraph_bilinear(t0, pos).x;
        }
    }
    let depth = sum * part / scale;
    return vec4f(exp(-absorption * depth), 0.0, 0.0, 0.0);
}
