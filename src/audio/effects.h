/**
 * @file audio/effects.h
 * @brief Effects of box.audio: the state of the effect components and what the core holds of
 * each effect slot.
 */

#ifndef BOX_AUDIO_MODULE_EFFECTS_H
#define BOX_AUDIO_MODULE_EFFECTS_H

#include <box.h>
#include "output.h"
#include "members.h"

typedef struct box_audio_module_t box_audio_module_t;

/** Type of the member an effect parameter is copied from */
typedef enum box_audio_effect_value_t {
    BOX_AUDIO_EFFECT_FLOAT = 0,  /**< A float */
    BOX_AUDIO_EFFECT_INT = 1,    /**< An int32_t or an enum */
    BOX_AUDIO_EFFECT_BOOL = 2    /**< A bool, 1 or 0 */
} box_audio_effect_value_t;

/** A parameter of an effect: the member of its component it is copied from */
typedef struct box_audio_effect_param_desc_t {
    uint16_t offset;      /**< Offset of the member in the component */
    uint8_t value;        /**< A box_audio_effect_value_t */
    bool frequency;       /**< It is a frequency, which AudioModOctaves applies to */
    uint8_t unit;         /**< Unit of the member, a box_audio_unit_t */
} box_audio_effect_param_desc_t;

/** An effect component: its kind in the core and the member of each of its parameters */
typedef struct box_audio_effect_desc_t {
    const ecs_entity_t *component; /**< Id of the component */
    uint32_t kind;        /**< A box_audio_effect_kind_t */
    int32_t count;        /**< Parameters, the others are 0 */
    box_audio_effect_param_desc_t params[BOX_AUDIO_EFFECT_PARAMS]; /**< Member of each */
    void (*derive)(const ecs_world_t *world, const void *ptr, float *params); /**< Set the
                           * parameters that are no copy of their member, NULL for none */
    bool (*reaches)(const void *ptr, int32_t param); /**< Whether a float parameter is a copy
                           * of its member as the component is, NULL when every one is */
} box_audio_effect_desc_t;

/** What box.audio did with an effect entity, one with an effect component such as Reverb */
typedef struct AudioEffectState {
    uint8_t slot;           /**< Slot of the effect in the core plus 1, 0 when it has none */
    bool refused;           /**< The error that every slot of the pool is taken was logged */
    bool twice;             /**< The error that two insert slots name it was logged */
    uint32_t frame;         /**< Frame of the module in which an insert slot named it last */
    uint32_t twice_frame;   /**< Frame in which a second insert slot named it last */
    ecs_entity_t channel;   /**< Bus entity of the insert slot that names it */
    uint8_t bus;            /**< Index of that bus in the core */
    uint8_t index;          /**< Index of the insert slot within the bus */
    bool unkeyed;           /**< The error that a vocoder has no modulator was logged */
    ecs_entity_t modulator; /**< Modulator of the vocoder when that error was logged */
    ecs_entity_t component; /**< Effect component of the entity, which gives its kind */
    uint8_t kind;           /**< A box_audio_effect_kind_t, BOX_AUDIO_EFFECT_NONE for none */
} AudioEffectState;

/** What box.audio sent for an effect slot of the core */
typedef struct box_audio_effect_sent_t {
    ecs_entity_t entity;    /**< Effect entity of the slot, 0 for a free slot */
    bool sent;              /**< The command was sent to the output */
    int32_t floats;         /**< Floats of memory the output gave the slot, 0 for none */
    uint32_t kind;          /**< Kind sent, BOX_AUDIO_EFFECT_NONE when off or bypassed */
    uint32_t bus;           /**< Bus index sent */
    uint32_t index;         /**< Insert slot sent */
    uint32_t key;           /**< Sidechain bus sent, BOX_AUDIO_BUS_NONE for none */
    float params[BOX_AUDIO_EFFECT_PARAMS]; /**< Parameters sent */
} box_audio_effect_sent_t;

extern ECS_COMPONENT_DECLARE(AudioEffectState);

/** Get the slot of an effect entity in the pool of the core.
 *
 * @param world The world
 * @param e The entity with an effect component
 * @return The slot, -1 when it has none
 */
int32_t box_audio_module_effect_slot(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the kind of effect of an entity: the kind of its effect component.
 *
 * @param world The world
 * @param e The entity
 * @param params Receives the BOX_AUDIO_EFFECT_PARAMS parameters of its kind, may be NULL
 * @return A box_audio_effect_kind_t, BOX_AUDIO_EFFECT_NONE for an entity that is no effect
 */
uint32_t box_audio_module_effect_kind(
    const ecs_world_t *world,
    ecs_entity_t e,
    float *params);

/** Get the effect components, in the order an entity that has several takes the first of.
 * A new effect is added to this table only.
 *
 * @param count Receives the number of components
 * @return The descriptions of the components
 */
const box_audio_effect_desc_t* box_audio_effect_descs(
    int32_t *count);

/** Get the description of an effect component.
 *
 * @param component The component
 * @return The description, NULL for a component that is no effect
 */
const box_audio_effect_desc_t* box_audio_effect_desc(
    ecs_entity_t component);

/** Find the parameter of an effect a float member of its component is copied to as the
 * component is: a member another one replaces, such as the time of a Delay with a sync, is
 * none.
 *
 * @param component The effect component
 * @param ptr The value of the component
 * @param offset Byte offset of the member in the component
 * @param frequency Receives whether the parameter is a frequency, which AudioModOctaves
 *  applies to
 * @return The index of the parameter, -1 when the member reaches none
 */
int32_t box_audio_effect_member_param(
    ecs_entity_t component,
    const void *ptr,
    int32_t offset,
    bool *frequency);

/** Get the effect component of an entity: the first of box_audio_effect_descs it has, which
 * gives its kind. An observer keeps it in AudioEffectState when effect components are added
 * and removed.
 *
 * @param world The world
 * @param e The entity
 * @return The component, 0 for an entity that is no effect
 */
ecs_entity_t box_audio_module_effect_component(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Build the parameters of an effect from a value of its component, the builder of the EFFECT
 * commands; the automation of the timeline runs it on a copy with an automated member.
 *
 * @param world The world, for the tempo of a synced Delay
 * @param component The effect component, such as ecs_id(AudioFilter)
 * @param ptr The value of the component, NULL for the kind alone
 * @param params Receives the BOX_AUDIO_EFFECT_PARAMS parameters, may be NULL
 * @return A box_audio_effect_kind_t, BOX_AUDIO_EFFECT_NONE for a component that is no effect
 */
uint32_t box_audio_module_effect_params(
    const ecs_world_t *world,
    ecs_entity_t component,
    const void *ptr,
    float *params);

/** Create the observer that keeps the effect component and kind of AudioEffectState, and set
 * the range and unit of each member of the effect components from the param of the core it
 * is copied to.
 *
 * @param world The world
 */
void box_audio_effect_kinds_init(
    ecs_world_t *world);

/** Give the effects that the insert slots of the channels name their slots of the pool and
 * their memory, and send their kind, place and parameters when they changed, into the batch of
 * the frame. A Disabled effect is sent as taken off, so it is bypassed with a fade.
 *
 * @param world The world
 * @param state The state, whose bus indices are current
 * @param t The transport
 */
void box_audio_effects_sync(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t);

#endif
