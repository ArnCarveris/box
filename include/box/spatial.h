/**
 * @file box/spatial.h
 * @brief Spatial index per scene over the world bounds of shapes.
 *
 * Static shapes are placed in a bounding volume hierarchy once and again on change. Shapes
 * with DynamicTransform share one leaf per mover, the entity that owns the tag, placed every
 * frame it moves.
 *
 * Ray casts and overlap queries are scoped to one scene and skip disabled entities. Prefabs and
 * SpatialIgnore subtrees are not indexed.
 */

#ifndef BOX_SPATIAL_H
#define BOX_SPATIAL_H

#include "types.h"

#ifdef BOX_SPATIAL_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Axes a layout rule applies to, as a bit set */
ECS_ENUM(SpatialAxis, {
    SpatialX = 1,   /**< The X axis */
    SpatialY = 2,   /**< The Y axis */
    SpatialZ = 4,   /**< The Z axis */
    SpatialXY = 3,  /**< The X and Y axes */
    SpatialXZ = 5,  /**< The X and Z axes */
    SpatialYZ = 6,  /**< The Y and Z axes */
    SpatialXYZ = 7  /**< All axes */
});

/** How a Fit scales an entity to the bounds of its target */
ECS_ENUM(FitMode, {
    SpatialStretch, /**< Scale every axis to fill the target */
    SpatialContain, /**< Scale uniformly so that every axis fits inside the target */
    SpatialCover    /**< Scale uniformly so that every axis covers the target */
});

/** Point on an axis of the bounds of an entity */
ECS_ENUM(AnchorPoint, {
    SpatialCenter, /**< Center of the bounds */
    SpatialMin,    /**< Minimum of the bounds */
    SpatialMax     /**< Maximum of the bounds */
});

/** Face of the bounds of an entity, which also orients the anchor */
ECS_ENUM(AnchorFace, {
    SpatialNone,   /**< No face */
    SpatialFront,  /**< Positive Z face */
    SpatialBack,   /**< Negative Z face */
    SpatialTop,    /**< Positive Y face */
    SpatialBottom, /**< Negative Y face */
    SpatialLeft,   /**< Negative X face */
    SpatialRight   /**< Positive X face */
});

/** Rotation of an entity aligned by SpatialAlign */
ECS_ENUM(AlignRotation, {
    SpatialKeep, /**< Keep the rotation of the entity */
    SpatialMatch /**< Match the rotation of the anchor of the target */
});

/** How Distribute spaces the children of an entity */
ECS_ENUM(DistributionMode, {
    SpatialSpaceBetween, /**< Equal gaps between children, none at the ends */
    SpatialSpaceAround,  /**< Equal space around every child, half gaps at the ends */
    SpatialSpaceEvenly,  /**< Equal gaps between children and at the ends */
    SpatialFixedGap      /**< Children separated by Distribute::gap, centered */
});

/** Error of a layout rule, reported with SpatialDiagnostic */
ECS_ENUM(SpatialError, {
    SpatialOk,               /**< No error */
    SpatialInvalidTarget,    /**< The target is not an alive entity */
    SpatialMissingBounds,    /**< An entity has no geometry bounds */
    SpatialZeroBounds,       /**< Bounds or a transform are zero-sized or singular */
    SpatialCycle,            /**< Layout rules depend on each other */
    SpatialImpossible,       /**< The rule has invalid values or cannot be satisfied */
    SpatialInvalidAnchor,    /**< The anchor has invalid values or an invalid frame */
    SpatialConflictingLayout /**< More than one layout rule places the entity */
});

/** Point and orientation on an entity that SpatialAlign aligns */
ECS_STRUCT(SpatialAnchor, {
    AnchorPoint x;      /**< Point on the X axis of the bounds */
    AnchorPoint y;      /**< Point on the Y axis of the bounds */
    AnchorPoint z;      /**< Point on the Z axis of the bounds */
    AnchorFace face;    /**< Face of the bounds, overrides the point on its axis */
    ecs_entity_t frame; /**< Child with an AttachmentFrame, overrides the point and face */
});

/** Scale an entity so that its bounds fit the bounds of a target */
ECS_STRUCT(Fit, {
    ecs_entity_t target; /**< Entity to fit to */
    SpatialAxis axes;    /**< Axes to fit, all axes when 0 */
    vec3 padding;        /**< Space kept free on both sides of every axis of the target */
    FitMode mode;        /**< How the axes are scaled */
});

/** Place an entity so that an anchor on it meets an anchor on a target */
ECS_STRUCT(SpatialAlign, {
    ecs_entity_t target;    /**< Entity to align to */
    SpatialAnchor self;     /**< Anchor on the entity */
    SpatialAnchor other;    /**< Anchor on the target */
    AlignRotation rotation; /**< Whether the entity takes the rotation of the target anchor */
    vec3 offset;            /**< Offset in the frame of the target anchor */
    vec3 rotation_offset;   /**< Rotation applied on top of the aligned rotation */
});

/** Repeat the children of an entity along an axis */
ECS_STRUCT(Array, {
    SpatialAxis axis;   /**< Single axis along which instances are placed */
    int32_t count;      /**< Number of instances of every child */
    float spacing;      /**< Distance between instances */
    vec3 rotation_step; /**< Rotation added per instance */
    vec3 scale_step;    /**< Scale added per instance */
});

/** Place the children of an entity next to each other along an axis */
ECS_STRUCT(Distribute, {
    SpatialAxis axis;      /**< Single axis along which children are placed */
    float span;            /**< Length to distribute over, no limit for SpatialFixedGap when 0 */
    DistributionMode mode; /**< How children are spaced */
    float gap;             /**< Gap between children for SpatialFixedGap */
});

/** Frame on the parent of an entity that a SpatialAnchor can refer to */
ECS_STRUCT(AttachmentFrame, {
    vec3 position; /**< Position in the space of the parent */
    vec3 rotation; /**< Rotation in the space of the parent */
});

/** The box around the shapes of an entity and of everything under it in world space, the
 * result of the script function box.spatial.bounds(entity). An entity without shapes under it
 * has the point of its world transform as its box. */
ECS_STRUCT(WorldBounds, {
    bool valid; /**< Whether the entity has shapes or a world transform */
    vec3 min;   /**< Minimum corner */
    vec3 max;   /**< Maximum corner */
});

/** Bounds of an entity managed by the layout, before Fit scales it */
ECS_STRUCT(IntrinsicBounds, {
    vec3 min; /**< Minimum in local space */
    vec3 max; /**< Maximum in local space */
});

/** Bounds of an entity managed by the layout, after Fit scales it */
ECS_STRUCT(ResolvedBounds, {
    vec3 min; /**< Minimum in local space */
    vec3 max; /**< Maximum in local space */
});

/** Size of the Box of a fitted entity, after Fit scales it */
ECS_STRUCT(ResolvedBox, {
    float x; /**< Size on the X axis */
    float y; /**< Size on the Y axis */
    float z; /**< Size on the Z axis */
});

/** Error of the layout rules of an entity */
ECS_STRUCT(SpatialDiagnostic, {
    SpatialError code;    /**< The error */
    ecs_entity_t related; /**< The entity the error is about */
});

/** Instance an Array created for one of its children */
ECS_STRUCT(ArrayInstance, {
    ecs_entity_t owner;     /**< The entity with the Array */
    ecs_entity_t prototype; /**< The child the instance was created from */
    int32_t index;          /**< Index of the instance in the array */
});

/** Keeps an entity and its descendants out of the spatial index, for actors that move every
 * frame and that no query needs, such as enemies: they then cost box.spatial.Update nothing.
 *
 * No query finds them: picks neither hit them nor are blocked by them, Interactive or not, nor
 * do move controllers, box_spatial_bounds, design mode or bake regions. Adding or removing the
 * tag takes effect in the next update. See docs/spatial.md.
 */
extern ECS_TAG_DECLARE(SpatialIgnore);


/** Solve the spatial layout for the inputs that changed since the last update.
 *
 * Entities that follow DynamicTransform move without change events, so what depends on them is
 * solved again on every update.
 *
 * @param world The world
 * @return Whether every layout rule was solved without error, false while results are written
 */
bool box_spatial_layout_update(
    ecs_world_t *world);

/** Register the box.spatial module.
 *
 * @param world The world
 */
void BoxSpatialImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
