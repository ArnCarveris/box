#pragma once

typedef void (*box_arch_quad_t)(void *ctx, vec3 a, vec3 b, vec3 c, vec3 d);

void box_arch_frame_emit(const ArchFrame *frame, box_arch_quad_t emit, void *ctx);
int32_t box_arch_outline(ArchStyle style, int32_t segments, float width, float spring,
    float rise, vec2 *out);
