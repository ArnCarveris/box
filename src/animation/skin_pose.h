/**
 * @file animation/skin_pose.h
 * @brief The pose an instance of a Skin has instead of that of its clip, as a ragdoll has.
 */

#ifndef BOX_ANIMATION_SKIN_POSE_H
#define BOX_ANIMATION_SKIN_POSE_H

#include "animation.h"

/** Bones a SkinPose has at most: the vectors free for them in the surface record of an instance,
 * box_surface_data_t.p[4] to p[21]. The shaders read p[20] and p[21] as the tints of surface
 * materials where p[21] is negative, which a packed bone never is. */
#define BOX_SKIN_POSE_BONES (18)

/** Distance along an axis that a packed bone can be moved by */
#define BOX_SKIN_POSE_REACH (8.0f)

/** Pose of the bones of an instance of a Skin that is drawn instead of its clip, a private
 * component. Every bone of the bake of the Skin has one. */
typedef struct SkinPose {
    vec4 bones[BOX_SKIN_POSE_BONES]; /**< box_skin_pose_pack of what moves the bind pose */
    vec3 min;     /**< Minimum of its bounds in the frame of the instance */
    vec3 max;     /**< Maximum of its bounds in the frame of the instance */
} SkinPose;

extern ECS_COMPONENT_DECLARE(SkinPose);

/** Pack the turn and shift that move a bone into a vector, for skin_pose of skin.wgsl.
 *
 * Every number is a whole one below 2^24, which a float keeps exactly. x, y and z have 16 bits of
 * the shift below the upper 8 of a component of the quaternion, w the index of its largest
 * component, which is left out, and the lower 7 bits of the others.
 *
 * @param turn The rotation, a unit quaternion
 * @param shift The translation after it
 * @param out Receives the vector
 */
void box_skin_pose_pack(
    const float turn[4],
    const float shift[3],
    float out[4]);

#endif
