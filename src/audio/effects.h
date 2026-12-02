/**
 * @file audio/effects.h
 * @brief Effects of box.audio: the state of the effect components and what the core holds of
 * each effect slot.
 */

#ifndef BOX_AUDIO_MODULE_EFFECTS_H
#define BOX_AUDIO_MODULE_EFFECTS_H

#include <box.h>
#include "output.h"

typedef struct box_audio_module_t box_audio_module_t;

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
} AudioEffectState;

/** What box.audio sent for an effect slot of the core */
typedef struct box_audio_effect_sent_t {
    ecs_entity_t entity;    /**< Effect entity of the slot, 0 for a free slot */
    uint32_t serial;        /**< Serial of the output the command was sent to */
    uint32_t memory;        /**< Serial of the output the memory was given to */
    int32_t floats;         /**< Floats of memory given on that output */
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

/** Largest number of effect components */
#define BOX_AUDIO_EFFECT_COMPONENTS (17)

/** Get the effect components, in the order an entity that has several takes the first of.
 *
 * Reverb, Equalizer, AudioFilter, Compressor, Gate, Delay, Phaser, Chorus, Saturator,
 * TransientShaper, FrequencyShifter, PitchShifter, PatternGate, Rotary, BeatRepeat, TapeStop and
 * Vocoder. A new effect is added here and to box_audio_module_effect_params.
 *
 * @param out Receives up to BOX_AUDIO_EFFECT_COMPONENTS components
 * @return Number of components
 */
int32_t box_audio_module_effect_components(
    ecs_entity_t *out);

/** Get the effect component of an entity: the first of box_audio_module_effect_components it
 * has, which gives its kind.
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
