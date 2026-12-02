// The TexFlow node: the gaussian weighted average of the input along the streamline
// through the texel, traced both ways in at most BOX_TEX_FLOW_TAPS midpoint steps a side.
//
// The field is read again at every step and a side stops where it vanishes. On the plane a
// position is in texels, wrapped. On the sphere it is a unit direction that a step turns along
// the great circle of the field projected on the tangent plane.

const BOX_TEX_FLOW_TAPS: i32 = 32;
const BOX_TEX_FLOW_EPSILON: f32 = 1e-6;

// Field at a position in texels of the plane, its constant without a node
fn box_tex_flow_field_plane(t: texture_2d<f32>, has: bool, constant: vec4f, pos: vec2f)
    -> vec2f {
    if (has) {
        return box_texgraph_bilinear(t, pos).xy;
    }
    return constant.xy;
}

// Unit tangent of the field at a direction of the sphere, 0 where the field vanishes
fn box_tex_flow_field_sphere(t: texture_2d<f32>, has: bool, constant: vec4f, d: vec3f)
    -> vec3f {
    var f = constant.xyz;
    if (has) {
        f = box_texgraph_bilinear(t, box_texgraph_sphere_position(d)).xyz;
    }
    let tangent = f - d * dot(f, d);
    let len = length(tangent);
    if (len <= BOX_TEX_FLOW_EPSILON) {
        return vec3f(0.0);
    }
    return tangent / len;
}

// Direction d turned by angle along the unit tangent of the sphere t
fn box_tex_flow_turn(d: vec3f, t: vec3f, angle: f32) -> vec3f {
    return normalize(d * cos(angle) + t * sin(angle));
}

// Weighted sum of the input along one side of the streak on the plane, xyzw the sum and the
// weights in the w of the second
fn box_tex_flow_side_plane(t0: texture_2d<f32>, t1: texture_2d<f32>, has_field: bool,
    field: vec4f, start: vec2f, sign: f32, taps: i32, step: f32, sigma: f32)
    -> array<vec4f, 2> {
    var pos = start;
    var sum = vec4f(0.0);
    var total = 0.0;
    for (var k = 1; k <= BOX_TEX_FLOW_TAPS; k ++) {
        if (k > taps) {
            break;
        }
        let a = box_tex_flow_field_plane(t1, has_field, field, pos);
        if (length(a) <= BOX_TEX_FLOW_EPSILON) {
            break;
        }
        let mid = pos + normalize(a) * sign * step * 0.5;
        var b = box_tex_flow_field_plane(t1, has_field, field, mid);
        if (length(b) <= BOX_TEX_FLOW_EPSILON) {
            b = a;
        }
        pos += normalize(b) * sign * step;
        let o = f32(k) * step;
        let w = exp(-0.5 * o * o / (sigma * sigma));
        sum += w * box_texgraph_bilinear(t0, pos);
        total += w;
    }
    return array<vec4f, 2>(sum, vec4f(0.0, 0.0, 0.0, total));
}

// Weighted sum of the input along one side of the streak on the sphere, as on the plane
fn box_tex_flow_side_sphere(t0: texture_2d<f32>, t1: texture_2d<f32>, has_field: bool,
    field: vec4f, start: vec3f, sign: f32, taps: i32, angle: f32, sigma: f32)
    -> array<vec4f, 2> {
    var d = start;
    var sum = vec4f(0.0);
    var total = 0.0;
    for (var k = 1; k <= BOX_TEX_FLOW_TAPS; k ++) {
        if (k > taps) {
            break;
        }
        let a = box_tex_flow_field_sphere(t1, has_field, field, d);
        if (dot(a, a) == 0.0) {
            break;
        }
        let mid = box_tex_flow_turn(d, a * sign, angle * 0.5);
        let m = box_tex_flow_field_sphere(t1, has_field, field, mid);
        var b = m - d * dot(m, d);
        if (length(b) <= BOX_TEX_FLOW_EPSILON) {
            b = a;
        }
        d = box_tex_flow_turn(d, normalize(b) * sign, angle);
        let o = f32(k);
        let w = exp(-0.5 * o * o / (sigma * sigma));
        sum += w * box_texgraph_bilinear(t0, box_texgraph_sphere_position(d));
        total += w;
    }
    return array<vec4f, 2>(sum, vec4f(0.0, 0.0, 0.0, total));
}

fn box_tex_flow(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, texel: vec2i,
    t0: texture_2d<f32>, t1: texture_2d<f32>, t2: texture_2d<f32>) -> vec4f {
    if (!box_texgraph_has(t0)) {
        return i[0];
    }
    let center = box_texgraph_load(t0, texel);
    let reach = max(bitcast<f32>(p[0].x), 0.0) * clamp(i[2].x, 0.0, 1.0);
    let texels = reach * box_texgraph_unit();
    if (!(texels > 0.0)) {
        return center;
    }
    let has_field = box_texgraph_has(t1);
    let taps = clamp(i32(ceil(texels - 1e-3)), 1, BOX_TEX_FLOW_TAPS);
    let sigma = f32(taps) / 3.0;
    var fwd: array<vec4f, 2>;
    var bwd: array<vec4f, 2>;
    if (box_texgraph_stage.domain == 1u) {
        let d = coords.xyz;
        let f = box_tex_flow_field_sphere(t1, has_field, i[1], d);
        if (dot(f, f) == 0.0) {
            return center;
        }
        let angle = reach * 2.0 * BOX_TEXGRAPH_PI / 512.0 / f32(taps);
        fwd = box_tex_flow_side_sphere(t0, t1, has_field, i[1], d, 1.0, taps, angle, sigma);
        bwd = box_tex_flow_side_sphere(t0, t1, has_field, i[1], d, -1.0, taps, angle,
            sigma);
    } else {
        let pos = vec2f(texel) + 0.5;
        if (length(box_tex_flow_field_plane(t1, has_field, i[1], pos)) <=
            BOX_TEX_FLOW_EPSILON) {
            return center;
        }
        let step = texels / f32(taps);
        let s = sigma * step;
        fwd = box_tex_flow_side_plane(t0, t1, has_field, i[1], pos, 1.0, taps, step, s);
        bwd = box_tex_flow_side_plane(t0, t1, has_field, i[1], pos, -1.0, taps, step, s);
    }
    return (center + fwd[0] + bwd[0]) / (1.0 + fwd[1].w + bwd[1].w);
}
