/**
 * @file render/packet_effect.h
 * @brief Packet records of the post effects of the views.
 */

#ifndef BOX_RENDER_PACKET_EFFECT_H
#define BOX_RENDER_PACKET_EFFECT_H

#include "render_packet.h"

/** Kind of an effect pass of a view */
typedef enum box_render_effect_kind_t {
    BOX_RENDER_EFFECT_TONEMAP,  /**< Tonemap, optionally scaled by an adapted exposure first */
    BOX_RENDER_EFFECT_EXPOSURE, /**< AutoExposure on its own: scales by the adapted exposure */
    BOX_RENDER_EFFECT_BLOOM,    /**< Bloom */
    BOX_RENDER_EFFECT_FOG,      /**< HeightFog */
    BOX_RENDER_EFFECT_SMAA,     /**< Smaa */
    BOX_RENDER_EFFECT_FXAA,     /**< Fxaa */
    BOX_RENDER_EFFECT_GRADING,  /**< ColorGrading */
    BOX_RENDER_EFFECT_VIGNETTE, /**< Vignette */
    BOX_RENDER_EFFECT_CHROMATIC_ABERRATION, /**< ChromaticAberration */
    BOX_RENDER_EFFECT_DEPTH_OF_FIELD /**< DepthOfField */
} box_render_effect_kind_t;

/** Resolved settings of a color grading pass */
typedef struct box_render_grading_t {
    ColorGrading settings;      /**< Clamped settings, lut is the entity */
    uint32_t lut;               /**< Texture handle of a strip LUT of a valid shape, 0 for none */
    int32_t lut_size;           /**< Slices of the LUT, its height, 0 for none */
    bool display;               /**< A Tonemap of the view runs before it, so the input is in
                                 *   display range */
} box_render_grading_t;

/** An effect pass of a view with its settings resolved, in the order of View.effects */
typedef struct box_render_effect_t {
    box_render_effect_kind_t kind; /**< Kind of pass */
    ecs_entity_t entity;        /**< Effect entity, keys the state the pass keeps across frames */
    ecs_entity_t exposure;      /**< AutoExposure entity whose adapted exposure scales, 0 none */
    AutoExposure auto_exposure; /**< Resolved exposure settings when exposure is set */
    union {                     /**< Resolved settings of the pass, which the kind selects */
        TonemapOperator tonemap;    /**< Operator of a tone map pass */
        Bloom bloom;                /**< Settings of a bloom pass */
        HeightFog fog;              /**< Settings of a fog pass */
        DepthOfField depth_of_field; /**< Settings of a depth of field pass */
        Smaa smaa;                  /**< Settings of an anti aliasing pass */
        Fxaa fxaa;                  /**< Settings of a fast anti aliasing pass */
        box_render_grading_t grading; /**< Settings of a color grading pass */
        Vignette vignette;          /**< Settings of a vignette pass */
        ChromaticAberration chromatic_aberration; /**< Settings of a chromatic aberration
                                                   *   pass */
    };
} box_render_effect_t;

#endif
