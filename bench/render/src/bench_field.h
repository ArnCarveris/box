/**
 * @file bench_field.h
 * @brief The field of 100k static boxes the Cull and Shadow suites render, shared by the
 * bench/render suites.
 */

#ifndef BENCH_RENDER_FIELD_H
#define BENCH_RENDER_FIELD_H

#include <box.h>
#include <bake_bench.h>

/** Boxes of the field along x */
#define BENCH_FIELD_X (400)

/** Boxes of the field along z */
#define BENCH_FIELD_Z (250)

/** A field of boxes on a floor lit by a sun */
typedef struct bench_field_desc_t {
    float fov;          /**< Vertical field of view of the camera in degrees */
    bool unculled;      /**< The view culls neither by frustum nor by occlusion */
    bool shadows;       /**< The view renders cascaded shadows */
    float far;          /**< DrawRange.far of every box, with a fade of a tenth of it, 0 for no
                         *   DrawRange */
    bool spots;         /**< 16 spot lights with shadows on a 4 by 4 grid light the boxes too */
    bool points;        /**< 8 point lights with shadows on a 4 by 2 grid light the boxes too,
                         *   each tile drawing its casters once per octant */
} bench_field_desc_t;

/** Create a headless world that renders a field of BENCH_FIELD_X by BENCH_FIELD_Z boxes into a
 * 1280x720 offscreen surface on the main thread, and run its first three frames.
 *
 * @param desc The field
 * @return The world
 */
ecs_world_t* bench_field(
    const bench_field_desc_t *desc);

#endif
