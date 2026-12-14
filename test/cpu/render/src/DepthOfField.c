/**
 * @file DepthOfField.c
 * @brief Tests for the circle of confusion of the depth of field: at the focus, the edges of the
 * sharp range and the ends of the transitions; the settings of the pass and of the tilt shift.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include "effects.h"

/** Get the default depth of field settings.
 *
 * @return The settings a constructed DepthOfField has
 */
static DepthOfField dof_defaults(void) {
    return (DepthOfField){
        .focus_distance = 10, .focus_range = 2, .near_transition = 4, .far_transition = 20,
        .max_radius = 0.01f, .near_blur = true
    };
}

/** Get the default tilt shift settings.
 *
 * @return The settings a constructed DepthOfField with mode DofTiltShift has
 */
static DepthOfField dof_tilt_defaults(void) {
    DepthOfField result = dof_defaults();
    result.mode = DofTiltShift;
    result.tilt_center = 0.55f;
    result.tilt_band = 0.08f;
    result.tilt_transition = 0.3f;
    return result;
}

void DepthOfField_focus_is_sharp(void) {
    // lighting/effects
    DepthOfField d = dof_defaults();
    test_flt(box_render_depth_of_field_coc(&d, 10), 0);
    test_flt(box_render_depth_of_field_coc(&d, 9.5f), 0);
    test_flt(box_render_depth_of_field_coc(&d, 10.5f), 0);

    d.focus_range = 0;
    test_flt(box_render_depth_of_field_coc(&d, 10), 0);
    test_assert(box_render_depth_of_field_coc(&d, 10.2f) > 0);
    test_assert(box_render_depth_of_field_coc(&d, 9.8f) < 0);
}

void DepthOfField_range_edges(void) {
    // lighting/effects
    DepthOfField d = dof_defaults();
    // The sharp range is 9..11
    test_flt(box_render_depth_of_field_coc(&d, 9), 0);
    test_flt(box_render_depth_of_field_coc(&d, 11), 0);
    test_assert(box_render_depth_of_field_coc(&d, 8.9f) < 0);
    test_assert(box_render_depth_of_field_coc(&d, 8.9f) > -0.05f);
    test_assert(box_render_depth_of_field_coc(&d, 11.1f) > 0);
    test_assert(box_render_depth_of_field_coc(&d, 11.1f) < 0.01f);
}

void DepthOfField_transition_ends(void) {
    // lighting/effects
    DepthOfField d = dof_defaults();
    // Near: 9 - 4 = 5 is full blur, halfway at 7
    test_flt(box_render_depth_of_field_coc(&d, 7), -0.5f);
    test_flt(box_render_depth_of_field_coc(&d, 5), -1);
    test_flt(box_render_depth_of_field_coc(&d, 1), -1);
    test_flt(box_render_depth_of_field_coc(&d, 0), -1);
    // Far: 11 + 20 = 31 is full blur, halfway at 21
    test_flt(box_render_depth_of_field_coc(&d, 21), 0.5f);
    test_flt(box_render_depth_of_field_coc(&d, 31), 1);
    test_flt(box_render_depth_of_field_coc(&d, 40), 1);
    test_flt(box_render_depth_of_field_coc(&d, 1e6f), 1);
}

void DepthOfField_hard_step(void) {
    // lighting/effects
    DepthOfField d = dof_defaults();
    d.near_transition = 0;
    d.far_transition = 0;
    test_flt(box_render_depth_of_field_coc(&d, 8.99f), -1);
    test_flt(box_render_depth_of_field_coc(&d, 9), 0);
    test_flt(box_render_depth_of_field_coc(&d, 11), 0);
    test_flt(box_render_depth_of_field_coc(&d, 11.01f), 1);
}

void DepthOfField_near_blur_off(void) {
    // lighting/effects
    DepthOfField d = dof_defaults();
    d.near_blur = false;
    test_flt(box_render_depth_of_field_coc(&d, 5), 0);
    test_flt(box_render_depth_of_field_coc(&d, 0.5f), 0);
    test_flt(box_render_depth_of_field_coc(&d, 10), 0);
    test_flt(box_render_depth_of_field_coc(&d, 40), 1);
}

void DepthOfField_settings_clamped(void) {
    // lighting/effects
    DepthOfField out;
    box_render_depth_of_field_settings(&(DepthOfField){.focus_distance = -1, .focus_range = -2,
        .near_transition = -3, .far_transition = -4, .max_radius = 0.2f, .near_blur = true},
        &out);
    test_flt(out.focus_distance, 0);
    test_flt(out.focus_range, 0);
    test_flt(out.near_transition, 0);
    test_flt(out.far_transition, 0);
    test_flt(out.max_radius, 0.05f);
    test_bool(out.near_blur, true);

    box_render_depth_of_field_settings(&(DepthOfField){.focus_distance = 3, .focus_range = 1,
        .near_transition = 2, .far_transition = 5, .max_radius = -1}, &out);
    test_flt(out.focus_distance, 3);
    test_flt(out.focus_range, 1);
    test_flt(out.near_transition, 2);
    test_flt(out.far_transition, 5);
    test_flt(out.max_radius, 0);
    test_bool(out.near_blur, false);
}

void DepthOfField_tilt_settings(void) {
    // lighting/effects
    DepthOfField out;
    DepthOfField in = dof_tilt_defaults();
    in.tilt_band = -1;
    in.tilt_transition = -1;
    box_render_depth_of_field_settings(&in, &out);
    test_int(out.mode, DofTiltShift);
    test_flt(out.tilt_band, 0);
    test_flt(out.tilt_transition, 0);
    test_flt(out.tilt_center, 0.55f);
    // A tilt shift has no near field
    test_bool(out.near_blur, false);

    in = dof_defaults();
    box_render_depth_of_field_settings(&in, &out);
    test_int(out.mode, DofCamera);
    test_bool(out.near_blur, true);
}
