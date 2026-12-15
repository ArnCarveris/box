/**
 * @file animation/skin_reduce.h
 * @brief Internal API that reduces the fused surface of a Skin: edge collapses that keep its
 * shape, its material borders and the bends of its joints, and the seams of its texture.
 */

#ifndef BOX_ANIMATION_SKIN_REDUCE_H
#define BOX_ANIMATION_SKIN_REDUCE_H

#include "skin.h"

/** Collapse the edges of a surface whose removal moves it less than an error, keeping its open
 * borders, the vertices that weigh bones differently and edges shorter than a length.
 *
 * @param vertices box_vertex_t, the surface is the vertices from first
 * @param data vec4, BOX_SKIN_DATA per vertex
 * @param indices uint32_t, the triangles of the surface are the indices from start
 * @param first The first vertex of the surface
 * @param start The first index of the surface
 * @param error Largest distance the surface may move
 * @param longest Longest edge a collapse may make
 */
void box_skin_reduce(
    ecs_vec_t *vertices,
    ecs_vec_t *data,
    ecs_vec_t *indices,
    int32_t first,
    int32_t start,
    float error,
    float longest);

/** Give the triangles of a surface whose u wraps around from 1 to 0 copies of their vertices on
 * the low side with u past 1, so the texture repeats across the seam.
 *
 * @param vertices box_vertex_t
 * @param data vec4, BOX_SKIN_DATA per vertex
 * @param indices uint32_t, the triangles of the surface are the indices from start
 * @param start The first index of the surface
 */
void box_skin_seams(
    ecs_vec_t *vertices,
    ecs_vec_t *data,
    ecs_vec_t *indices,
    int32_t start);

#endif
