/**
 * @file geometry/arch_frame.h
 * @brief Arch outlines and frame geometry.
 */

#pragma once

#include <box.h>

typedef void (*box_arch_quad_t)(void *ctx, vec3 a, vec3 b, vec3 c, vec3 d);

/** Emit each face of an arch frame through a callback.
 *
 * @param frame Frame dimensions and profile
 * @param emit Callback for each face
 * @param ctx Callback context
 */
void box_arch_frame_emit(
    const ArchFrame *frame,
    box_arch_quad_t emit,
    void *ctx);

/** Sample the opening between the spring points.
 *
 * @param style Arch profile
 * @param segments Number of curve segments
 * @param width Width
 * @param spring Height at the base of the arch
 * @param rise Height above the spring line
 * @param out Receives the points of the outline
 * @return Number of points written
 */
int32_t box_arch_outline(
    ArchStyle style,
    int32_t segments,
    float width,
    float spring,
    float rise,
    vec2 *out);
