/**
 * @file box/animation.h
 * @brief Keyframe animation: clips of tracks that key one numeric member of a component, and
 * the Animator that plays a clip on an entity.
 *
 * A clip is an entity with AnimationClip whose children have AnimationTrack. An Animator writes
 * the sampled values into the real components on the game thread. See docs/animation.md.
 */

#ifndef BOX_ANIMATION_H
#define BOX_ANIMATION_H

#include "curve.h"
#include "geometry.h"

#ifdef BOX_ANIMATION_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** One numeric member of one component of one entity, keyed by a curve. A child of its clip.
 *
 * Rotation is Euler angles: each axis is its own track with no shortest path. An invalid track
 * logs one error naming the clip, the track and the reason when it is set, and is skipped.
 */
ECS_STRUCT(AnimationTrack, {
    ecs_entity_t component; /**< Component the track writes */
    char *member;           /**< Path of a numeric member, such as "y" or "color.r" */
    char *target;           /**< Path relative to the animated entity, NULL for itself */
    Curve curve;            /**< Keys: seconds from the clip start, value in the member unit */
});

/** Keyframe animation: an entity whose children with AnimationTrack are its tracks. */
ECS_STRUCT(AnimationClip, {
    float duration;         /**< Seconds; 0 for the time of the last key of any track */
});

/** How an Animator wraps its time at the ends of its clip */
ECS_ENUM(AnimationMode, {
    AnimationOnce = 0,    /**< Plays to the end and holds the last value */
    AnimationLoop = 1,    /**< Starts over at the end */
    AnimationPingPong = 2 /**< Plays back and forth */
});

/** Plays a clip on its entity and, through the target paths of the tracks, its descendants.
 *
 * Constructed with speed 1 and AnimationLoop. Each instance of a prefab owns its copy, so it
 * keeps its own time. One clip per entity: to play two, give each its own child with Animator.
 * An entity a track writes Position, Rotation or Scale of gets its own DynamicTransform. It
 * plays with the GameClock, or with the time of the world when the entity has UnscaledTime.
 */
ECS_STRUCT(Animator, {
    ecs_entity_t clip;  /**< Entity with AnimationClip */
    float time;         /**< Seconds into the clip, written by the system, may be set to seek */
    float speed;        /**< Multiplier of the frame delta, default 1, may be negative */
    AnimationMode mode; /**< Default AnimationLoop */
    bool paused;        /**< Holds the time; the values are still written once when it changes */
    bool finished;      /**< A clip in AnimationOnce reached its end, written by the system */
});

/** Surface kind of a skinned mesh (box_surface_data_t.p[0][0]), placed by the vertex stages */
#define BOX_SKIN_SURFACE (17)

/** Bones that move one vertex of a skinned mesh at most */
#define BOX_SKIN_INFLUENCES (4)

/** Skinned mesh: the shapes below a rig merged into one mesh that the vertex stages deform.
 *
 * A shape, inherited by prefab instances. The bones are the root of the rig and the entities
 * the tracks of the clips write Position, Rotation or Scale of. The Animator of an instance
 * selects a clip; its pose is sampled on the CPU every frame and written to no component.
 *
 * The Rgb, PbrMaterial and PbrTextures of each shape of the rig become per vertex values: the
 * color and roughness multiply those of the instance, whose PbrTextures show on the shapes
 * that have their own. Shapes with SkinFuse merge into one smooth surface.
 */
ECS_STRUCT(Skin, {
    ecs_entity_t rig;               /**< Prefab whose hierarchy of shapes is the mesh */
    ecs_vec(ecs_entity_t) clips;    /**< Clips an Animator of an instance can play */
    float blend;                    /**< Distance from a joint within which the vertices blend
                                     *   between its two bones, default 0 for rigid parts */
    float fade;                     /**< Seconds an instance blends from its pose into a clip
                                     *   its Animator switches to, 0 to cut */
    float cell;                     /**< Size of the cells the fused surface of the rig is
                                     *   meshed at, 0 for 0.015; each level of detail doubles it */
});

/** A shape of the rig of a Skin fused with the other fused shapes of the rig into one smooth
 * surface. A vertex of the surface bends with the bones of the shapes nearest to it, so the
 * surface deforms smoothly at the joints instead of as rigid parts.
 *
 * Fuses a Sphere, IcoSphere, Capsule, Cylinder, Cone, Box, RoundedBox, Torus or Lathe (solid,
 * without its inner wall). A vertex takes the material and texture of its nearest shape.
 */
ECS_STRUCT(SkinFuse, {
    float smooth;                   /**< Distance over which it blends into the fused shapes
                                     *   before it, 0 for a sharp union */
    float reach;                    /**< Distance within which its vertices follow the bones
                                     *   that pass through it, such as the legs in a skirt;
                                     *   0 to follow its own bone and the bones next to it */
});

/** Index of a clip in the clips of a Skin.
 *
 * @param skin The skin
 * @param clip The clip
 * @return The index, -1 when the skin does not have the clip
 */
int32_t box_skin_clip(
    const Skin *skin,
    ecs_entity_t clip);

/** Duration of a clip.
 *
 * @param world The world
 * @param clip Entity with AnimationClip
 * @return The duration, or when it is 0 the time of the last key of its valid tracks
 */
float box_animation_clip_duration(
    const ecs_world_t *world,
    ecs_entity_t clip);

/** Register the box.animation module.
 *
 * @param world The world
 */
void BoxAnimationImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
