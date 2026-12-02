// The octants of a point light tile in the shadow atlas, shared by the casters of the shadow
// pass and the grass and by the lookup of the forward pass.
#pragma once

// 1 / sqrt(3), the length of the axis of an octant of a point light tile
const OCTANT_AXIS: f32 = 0.57735026919;

// Axis signs of an octant: bit 0 negates x, bit 1 y and bit 2 z.
fn octant_signs(octant: u32) -> vec3f {
    let bits = vec3u(octant) & vec3u(1u, 2u, 4u);
    return select(vec3f(1.0), vec3f(-1.0), bits != vec3u(0u));
}

// Clip position of an offset from a point light in an octant of axis signs, between the near
// and far planes (ProjectOctahedralShadowFacePosition of Esoterica): x, y the octahedral
// unfolding, the octants with negative z folded out to the corners of the square, y negated to
// the framebuffer orientation; w the distance along the axis of the octant and reversed Z depth
// near * (far - w) / (w * (far - near)).
fn octant_project(v: vec3f, signs: vec3f, planes: vec2f) -> vec4f {
    let fold = select(0.0, 1.0, signs.z < 0.0);
    let near_ = planes.x;
    let far_ = planes.y;
    let scale = near_ / (far_ - near_);
    let offset = near_ * far_ / (far_ - near_);
    let axis = OCTANT_AXIS * dot(signs, v);
    return vec4f(
        OCTANT_AXIS * (v.x + fold * signs.x * signs.z * v.z),
        -OCTANT_AXIS * (v.y + fold * signs.y * signs.z * v.z),
        offset - scale * axis,
        axis);
}
