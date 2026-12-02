// The 12 edges of a box drawn as a line list of 24 vertices, shared by the debug views of the
// bounding volume trees and the probes.
#pragma once

// End i of the 12 edges of the unit box from (0, 0, 0) to (1, 1, 1): edge i / 2 runs along axis
// i / 8.
fn box_edge_end(i: u32) -> vec3f {
    let edge = i / 2u;
    let axis = edge / 4u;
    let k = edge % 4u;
    let e = f32(i & 1u);
    let b0 = f32(k & 1u);
    let b1 = f32((k >> 1u) & 1u);
    var c = vec3f(b0, b1, e);
    if (axis == 0u) {
        c = vec3f(e, b0, b1);
    } else if (axis == 1u) {
        c = vec3f(b0, e, b1);
    }

    return c;
}
