// The world box and the page slot of an instance of a culled batch, shared by the cull of the
// views (cull.wgsl) and of the probe bakes (bake_sh.wgsl). The includer declares slot_lists, the
// slots of the batches that list theirs.
#pragma once

// World space box around an instance.
struct InstanceBox {
    center: vec3f,
    extent: vec3f,
};

// The box of a mesh around center with half extents extent moved into world space by the model
// matrix of an instance.
fn instance_box(m: mat4x4f, center: vec3f, extent: vec3f) -> InstanceBox {
    let c0 = m[0].xyz;
    let c1 = m[1].xyz;
    let c2 = m[2].xyz;
    return InstanceBox(c0 * center.x + c1 * center.y + c2 * center.z + m[3].xyz,
        abs(c0) * extent.x + abs(c1) * extent.y + abs(c2) * extent.z);
}

// Page slot of instance index of a batch: its slots in order from first, or for a batch that
// lists them (list) the slot at its entry in slot_lists.
fn listed_slot(first: u32, list: u32, index: u32) -> u32 {
    var result = first + index;
    if (list != 0u) {
        result = slot_lists[first + index];
    }

    return result;
}
