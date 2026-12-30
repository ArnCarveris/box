/**
 * @file animation/skin_pose.c
 * @brief Packs the pose of a bone for the surface record of an instance.
 */

#include "skin_pose.h"
#include <math.h>

ECS_COMPONENT_DECLARE(SkinPose);

/** Get a number as a whole one.
 *
 * @param value The number, from -1 to 1
 * @param most The whole number of 1
 * @return The whole number, 0 for -1
 */
static uint32_t box_skin_pose_whole(
    float value,
    float most)
{
    return (uint32_t)lroundf((glm_clamp(value, -1, 1) * 0.5f + 0.5f) * most);
}

void box_skin_pose_pack(
    const float turn[4],
    const float shift[3],
    float out[4])
{
    uint32_t largest = 0, low = 0;
    for (uint32_t i = 1; i < 4; i ++) {
        largest = fabsf(turn[i]) > fabsf(turn[largest]) ? i : largest;
    }

    float scale = turn[largest] < 0 ? -GLM_SQRT2f : GLM_SQRT2f;
    for (uint32_t i = 0; i < 3; i ++) {
        uint32_t part = box_skin_pose_whole(scale * turn[i < largest ? i : i + 1], 32767);
        uint32_t move = box_skin_pose_whole(shift[i] / BOX_SKIN_POSE_REACH, 65535);
        out[i] = (float)(move + ((part >> 7) << 16));
        low |= (part & 127) << (7 * i);
    }

    out[3] = (float)(largest | (low << 2));
}
