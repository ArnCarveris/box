/**
 * @file render/packet_transition.h
 * @brief Packet records of the transitions the render thread resolves.
 */

#ifndef BOX_RENDER_PACKET_TRANSITION_H
#define BOX_RENDER_PACKET_TRANSITION_H

#include "render_packet.h"

/** Components whose rendered value can transition, the index of their entry in the layout table
 * of the resolver (box_render_transition_layout) */
typedef enum box_render_transition_component_t {
    BOX_RENDER_TRANSITION_POSITION = 0,     /**< Position */
    BOX_RENDER_TRANSITION_ROTATION,         /**< Rotation */
    BOX_RENDER_TRANSITION_SCALE,            /**< Scale */
    BOX_RENDER_TRANSITION_RGB,              /**< Rgb */
    BOX_RENDER_TRANSITION_OPACITY,          /**< Opacity */
    BOX_RENDER_TRANSITION_ALPHA_CUTOFF,     /**< AlphaCutoff */
    BOX_RENDER_TRANSITION_TINT,             /**< Tint */
    BOX_RENDER_TRANSITION_PBR_MATERIAL,     /**< PbrMaterial */
    BOX_RENDER_TRANSITION_EMISSIVE,         /**< Emissive */
    BOX_RENDER_TRANSITION_TEXTURE_TRANSFORM, /**< TextureTransform */
    BOX_RENDER_TRANSITION_TRANSMISSION,     /**< Transmission */
    BOX_RENDER_TRANSITION_CLEAR_COAT,       /**< ClearCoat */
    BOX_RENDER_TRANSITION_ANISOTROPY,       /**< SpecularAnisotropy */
    BOX_RENDER_TRANSITION_SHEEN,            /**< Sheen */
    BOX_RENDER_TRANSITION_DIFFUSE_TRANSMISSION, /**< DiffuseTransmission */
    BOX_RENDER_TRANSITION_FRESNEL,          /**< Fresnel */
    BOX_RENDER_TRANSITION_DISTORTION,       /**< Distortion */
    BOX_RENDER_TRANSITION_BOX_SHADOW,       /**< BoxShadow */
    BOX_RENDER_TRANSITION_BORDER,           /**< Border */
    BOX_RENDER_TRANSITION_POINT_LIGHT,      /**< PointLight */
    BOX_RENDER_TRANSITION_SPOT_LIGHT,       /**< SpotLight */
    BOX_RENDER_TRANSITION_COMPONENTS        /**< Number of transitionable components */
} box_render_transition_component_t;

/** Bytes of the largest transitionable component (SpotLight), the size of a value in a record,
 * a multiple of 4 so a value holds floats */
#define BOX_RENDER_TRANSITION_VALUE (28)

/** Fields of the transitionable component with the most fields: BoxShadow, four floats and
 * the four bytes of its color */
#define BOX_RENDER_TRANSITION_FIELDS (8)

/** What a transition record does */
typedef enum box_render_transition_op_t {
    BOX_RENDER_TRANSITION_CREATE = 0,   /**< A node exists, with no values */
    BOX_RENDER_TRANSITION_DESTROY,      /**< A node no longer exists, its values are dropped */
    BOX_RENDER_TRANSITION_START,        /**< A component of a node has a new target */
    BOX_RENDER_TRANSITION_POSE,         /**< The rendered world matrix of a node with an active
                                         *   transform transition, for this packet */
    BOX_RENDER_TRANSITION_SLOT,         /**< A transform in the packet data that a node moves,
                                         *   patched with W_r(node) * rel (the target chain
                                         *   from the node with the instance matrix) */
    BOX_RENDER_TRANSITION_MATERIAL,     /**< A box_render_material_t of the material table in
                                         *   the packet data, packed again from the rendered
                                         *   values of the nodes that own its components */
    BOX_RENDER_TRANSITION_SHADING,      /**< A box_render_shading_t of a 2D shape or a glyph, or
                                         *   a box_render_mesh_shading_t of a mesh shape, in the
                                         *   packet data, written again the same way */
    BOX_RENDER_TRANSITION_FADE,         /**< The rendered tints and opacity of a node with an
                                         *   active Tint or Opacity transition, for this packet,
                                         *   composed from its parent node */
    BOX_RENDER_TRANSITION_SHADOW_BOX,   /**< The transform and the box_render_shading_t of the
                                         *   shadow of a 2D shape, resolved again from the
                                         *   box_draw_transition_box_shadow_t and its node */
    BOX_RENDER_TRANSITION_LIGHT         /**< A box_render_light_t of a light buffer upload in
                                         *   the packet data, written again from the
                                         *   box_render_transition_light_t and the rendered
                                         *   light and Rgb of its nodes */
} box_render_transition_op_t;

/** What a light record points at in the packet data: the target of a light whose light
 * component or Rgb transitions. The node of the record renders the PointLight or SpotLight,
 * 0 when it is at its target. */
typedef struct box_render_transition_light_t {
    uint32_t kind;          /**< 0 for a directional, 1 for a point and 2 for a spot light */
    uint32_t rgb_node;      /**< Node whose Rgb the light renders, 0 for the target Rgb */
    float values[4];        /**< Target intensity, range, inner and outer angle */
    float scale[3];         /**< Per channel factor the extract applied to the color of the
                             *   light after its Rgb and intensity: the attenuation of a sun or
                             *   moon, the square of the world scale for the others */
    float range_scale;      /**< Factor the extract applied to the range: the uniform world
                             *   scale of a point or spot light, 1 for a directional light */
    uint8_t rgb[3];         /**< Target Rgb, white without one */
    uint8_t has_rgb;        /**< The light has an Rgb */
} box_render_transition_light_t;

/** What a fade record points at in the packet data: the composed Tint and Opacity of the
 * entities between a node and its parent node, and the target Tint and Opacity of the node.
 *
 * A tint maps a display encoded color c to c * keep + add. The node composes its parent node,
 * these and its own values in that order; nothing is divided, so an opacity of 0 works. */
typedef struct box_render_transition_fade_t {
    float add[3];           /**< Composed tints from the parent node down to the parent of the
                             *   node, both excluded, or of every ancestor without a parent
                             *   node, weighted by what the later tints keep */
    float keep;             /**< Product of one minus the strength of those tints */
    float alpha;            /**< Product of the opacities of those entities */
    float opacity;          /**< Target Opacity of the node, when present */
    uint8_t tint[4];        /**< Target Tint of the node, r, g, b, a, when present */
    uint32_t present;       /**< 1 << BOX_RENDER_TRANSITION_TINT and
                             *   1 << BOX_RENDER_TRANSITION_OPACITY when the node has them */
} box_render_transition_fade_t;

/** What a pose record points at in the packet data: the target chain of a node and the target
 * pose its own components fall back to when they do not transition.
 *
 * The rendered world matrix of the node is W_r(parent) * rel * L_r, or rel * L_r without a
 * parent node, where L_r is the local matrix (box_transform_local) of the rendered position
 * minus offset, rotation and scale. The world matrices are relative to the render origin of the
 * packet: a root has the render origin as offset, which the position loses in f64. */
typedef struct box_render_transition_pose_t {
    float rel[4][4];        /**< Column major: the target locals from the parent node down to
                             *   the parent of the node, or without a parent node the target
                             *   world matrix of its parent relative to the render origin
                             *   (identity for a root) */
    double offset[3];       /**< Subtracted from the position, the render origin for a root */
    double position[3];     /**< Target Position */
    float rotation[3];      /**< Target Rotation, 0 without one */
    float scale[3];         /**< Target Scale, 1 without one */
} box_render_transition_pose_t;

/** A change the game thread found for the transition resolver of the render thread.
 *
 * A start without a previous value of the component, or with a duration and delay of 0, sets
 * the value without a transition; any other start transitions from the value the node renders
 * at the start time to the target. The records of a packet apply in the order they were made.
 *
 * Pose and slot records come every frame a node moves, parent nodes first; fade records every
 * frame a Tint or Opacity runs, parent nodes first; material, shading and box shadow records
 * every frame they run, one per record, box shadows after the poses they read; light records
 * every frame a light transitions, one per light of an uploaded light buffer.
 */
typedef struct box_render_transition_record_t {
    box_render_transition_op_t op;  /**< What the record does */
    uint32_t node;                  /**< Node id, from 1 */
    uint32_t parent;                /**< Parent node of a pose or a fade, or the node that
                                     *   moves the shape of a box shadow, 0 for none */
    uint32_t data;                  /**< Packet data offset of the pose of a pose, the rel
                                     *   matrix of a slot, the box_render_transition_fade_t of a
                                     *   fade, the box_render_transition_light_t of a light,
                                     *   else the box_draw_transition_*_t of its op */
    uint32_t offset;                /**< Packet data offset of the box_render_transform_t a
                                     *   slot patches, or of the record a material or shading
                                     *   record patches, the shading of a box shadow, the
                                     *   box_render_light_t of a light */
    box_render_transition_component_t component; /**< Component of a start */
    TimingFunction timing_function; /**< Curve of a start */
    TransitionBezier bezier;        /**< Handles of a CubicBezier start, zero for the others */
    float delay;                    /**< Seconds the value holds still after the start */
    float duration;                 /**< Seconds from the end of the delay to the target */
    double start;                   /**< World time of the start, the time of its packet */
    uint8_t value[BOX_RENDER_TRANSITION_VALUE]; /**< Target in the layout of the component,
                                     *   padding zeroed */
} box_render_transition_record_t;

#endif
