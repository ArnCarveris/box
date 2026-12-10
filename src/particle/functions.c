/**
 * @file particle/functions.c
 * @brief The gradient edits and curve defaults of box.particle, and the script functions that
 * read and edit the gradients of components for an editor, returned as script text.
 */

#include <box.h>
#include <math.h>
#include <string.h>
#include "curves.h"
#include "functions.h"
#include "../std/std.h"

/** The operation of a gradient edit function, the context of its callback */
typedef enum box_particle_edit_t {
    BoxParticleEditInsert,  /**< Insert a key at a time */
    BoxParticleEditMove,    /**< Move a key to a time */
    BoxParticleEditErase    /**< Remove a key */
} box_particle_edit_t;

/** A curve member of a particle component and the value it has without keys */
typedef struct box_particle_curve_default_t {
    const char *member;     /**< Name of the member */
    float value;            /**< Its value without keys */
} box_particle_curve_default_t;

/** The curve members of ParticleCurves that are not 1 without keys */
static const box_particle_curve_default_t box_particle_curves_zero[] = {
    { "rotation", 0.0f }
};

/** The curve members of ParticleMotion that are not 1 without keys */
static const box_particle_curve_default_t box_particle_motion_zero[] = {
    { "velocity_x", 0.0f }, { "velocity_y", 0.0f }, { "velocity_z", 0.0f },
    { "force_x", 0.0f }, { "force_y", 0.0f }, { "force_z", 0.0f }
};

/** Look up a member in a table of defaults.
 *
 * @param table The table
 * @param count Number of entries
 * @param member Name of the member
 * @param value Receives the value when the table has the member
 * @return Whether it does
 */
static bool box_particle_default_find(
    const box_particle_curve_default_t *table,
    int32_t count,
    const char *member,
    float *value)
{
    bool result = false;
    int32_t i;
    for (i = 0; i < count && !result; i ++) {
        if (!strcmp(table[i].member, member)) {
            *value = table[i].value;
            result = true;
        }
    }

    return result;
}

/** Check whether a struct type has a member of a type.
 *
 * @param world The world
 * @param type The struct type
 * @param member Name of the member
 * @param member_type The type of the member
 * @return Whether it does
 */
static bool box_particle_has_member(
    const ecs_world_t *world,
    ecs_entity_t type,
    const char *member,
    ecs_entity_t member_type)
{
    const EcsStruct *st = type ? ecs_get(world, type, EcsStruct) : NULL;
    const ecs_member_t *members = st ? ecs_vec_first_t(&st->members, ecs_member_t) : NULL;
    int32_t i, count = st ? ecs_vec_count(&st->members) : 0;
    bool result = false;
    for (i = 0; i < count && !result; i ++) {
        result = members[i].type == member_type && !strcmp(members[i].name, member);
    }

    return result;
}

float box_particle_curve_default(
    ecs_entity_t component,
    const char *member)
{
    float result = 0.0f;
    const char *name = member ? member : "";
    if (component == ecs_id(ParticleCurves)) {
        result = 1.0f;
        box_particle_default_find(box_particle_curves_zero, 1, name, &result);
    } else if (component == ecs_id(ParticleMotion)) {
        result = 1.0f;
        box_particle_default_find(box_particle_motion_zero, 6, name, &result);
    } else if (component == ecs_id(ParticleTimeline) || component == ecs_id(ParticleLight)) {
        result = 1.0f;
    }

    return result;
}

/** Fill the curves of the three channels of a gradient: the linear values of the channels of its
 * keys, as box_particle_gradient_bake blends them.
 *
 * @param gradient The gradient
 * @param channels Receives a curve per channel, their keys to free with ecs_vec_fini_t
 */
static void box_particle_gradient_channels(
    const ParticleGradient *gradient,
    Curve *channels)
{
    const ParticleGradientKey *keys = ecs_vec_first_t(&gradient->keys, ParticleGradientKey);
    int32_t c, i, count = ecs_vec_count(&gradient->keys);
    for (c = 0; c < 3; c ++) {
        channels[c].kind = gradient->kind;
        ecs_vec_init_t(NULL, &channels[c].keys, CurveKey, count);
        for (i = 0; i < count; i ++) {
            const rgb *color = &keys[i].color;
            uint8_t v = c == 0 ? color->r : (c == 1 ? color->g : color->b);
            *ecs_vec_append_t(NULL, &channels[c].keys, CurveKey) = (CurveKey){
                .time = keys[i].time, .value = box_srgb8_to_linear(v) };
        }
    }
}

/** Encode a linear channel as a display encoded byte.
 *
 * @param value The linear value
 * @return The byte, clamped to 0 to 255
 */
static uint8_t box_particle_display_byte(
    float value)
{
    float v = value > 0.0f ? (value < 1.0f ? value : 1.0f) : 0.0f;

    return (uint8_t)(box_linear_to_srgb(v) * 255.0f + 0.5f);
}

/** Get the color of the channel curves of a gradient at a time.
 *
 * @param channels The curves of the channels
 * @param time The time
 * @return The display encoded color
 */
static rgb box_particle_channels_color(
    const Curve *channels,
    float time)
{
    return (rgb){
        .r = box_particle_display_byte(box_curve_value(&channels[0], time, 1.0f)),
        .g = box_particle_display_byte(box_curve_value(&channels[1], time, 1.0f)),
        .b = box_particle_display_byte(box_curve_value(&channels[2], time, 1.0f))
    };
}

rgb box_particle_gradient_color(
    const ParticleGradient *gradient,
    float time)
{
    rgb result = { 255, 255, 255 };
    Curve channels[3];
    int32_t c;
    if (ecs_vec_count(&gradient->keys) && box_particle_gradient_valid(gradient)) {
        box_particle_gradient_channels(gradient, channels);
        result = box_particle_channels_color(channels, time);
        for (c = 0; c < 3; c ++) {
            ecs_vec_fini_t(NULL, &channels[c].keys, CurveKey);
        }
    }

    return result;
}

int32_t box_particle_gradient_insert(
    ParticleGradient *gradient,
    float time)
{
    ParticleGradientKey *keys = ecs_vec_first_t(&gradient->keys, ParticleGradientKey);
    int32_t count = ecs_vec_count(&gradient->keys), i, at = 0;
    int32_t result = -1;
    if (!isfinite(time)) {
        goto done;
    }

    for (i = 0; i < count; i ++) {
        if (fabsf(keys[i].time - time) < BOX_CURVE_KEY_GAP) {
            result = i;
            goto done;
        }

        if (keys[i].time < time) {
            at = i + 1;
        }
    }

    rgb color = box_particle_gradient_color(gradient, time);
    ecs_vec_append_t(NULL, &gradient->keys, ParticleGradientKey);
    keys = ecs_vec_first_t(&gradient->keys, ParticleGradientKey);
    for (i = count; i > at; i --) {
        keys[i] = keys[i - 1];
    }

    keys[at] = (ParticleGradientKey){ .time = time, .color = color };
    result = at;
done:
    return result;
}

void box_particle_gradient_move(
    ParticleGradient *gradient,
    int32_t index,
    float time)
{
    ParticleGradientKey *keys = ecs_vec_first_t(&gradient->keys, ParticleGradientKey);
    int32_t count = ecs_vec_count(&gradient->keys);
    if (index < 0 || index >= count || !isfinite(time)) {
        goto done;
    }

    float lo = index > 0 ? keys[index - 1].time + BOX_CURVE_KEY_GAP : -INFINITY;
    float hi = index < count - 1 ? keys[index + 1].time - BOX_CURVE_KEY_GAP : INFINITY;
    if (lo <= hi) {
        keys[index].time = time < lo ? lo : time > hi ? hi : time;
    }

done:
    return;
}

void box_particle_gradient_erase(
    ParticleGradient *gradient,
    int32_t index)
{
    ParticleGradientKey *keys = ecs_vec_first_t(&gradient->keys, ParticleGradientKey);
    int32_t count = ecs_vec_count(&gradient->keys), i;
    if (index >= 0 && index < count) {
        for (i = index; i < count - 1; i ++) {
            keys[i] = keys[i + 1];
        }

        ecs_vec_remove_last(&gradient->keys);
    }
}

/** Find the list of keys of a gradient that the entity, component, member and list arguments
 * of a function name, as a gradient of its kind with those keys.
 *
 * @param ctx The call context
 * @param argv The arguments, the entity, component, member and list first
 * @param read Whether to report the component as read, for a reactive function
 * @param out Receives the list
 * @return Whether the list exists
 */
static bool box_particle_fn_list(
    const ecs_function_ctx_t *ctx,
    const ecs_value_t *argv,
    bool read,
    box_curve_list_t *out)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    ecs_id_t component = *(ecs_id_t*)argv[1].ptr;
    if (read && e && component && ecs_is_alive(world, e) && ecs_id_is_valid(world, component)) {
        ecs_function_read(ctx, e, component);
        ecs_function_read_has(ctx, e, component);
    }

    return box_curve_list_find(world, e, component, box_std_arg_str(argv, 2),
        box_std_arg_str(argv, 3), ecs_id(ParticleGradientKey), out);
}

/** The gradient_keys function: the keys of a list of a gradient member of a component.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, the component, the member and the list
 * @param result Receives the keys, none when there is no such list
 */
static void box_particle_gradient_keys_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    box_curve_list_t list;
    (void)argc;
    if (box_particle_fn_list(ctx, argv, true, &list)) {
        const ParticleGradientKey *keys = ecs_vec_first_t(list.keys, ParticleGradientKey);
        int32_t i, count = ecs_vec_count(list.keys);
        for (i = 0; i < count; i ++) {
            *ecs_vec_append_t(NULL, result->ptr, ParticleGradientKey) = keys[i];
        }
    }
}

/** The gradient_samples function: the display encoded colors of a list of a gradient member at
 * evenly spaced times from 0 to 1, as box_particle_gradient_color gives them.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, the component, the member, the list and the number of samples
 * @param result Receives the colors, none when there is no such list
 */
static void box_particle_gradient_samples_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    box_curve_list_t list;
    int32_t c, i, count = *(int32_t*)argv[4].ptr;
    Curve channels[3];
    (void)argc;
    if (box_particle_fn_list(ctx, argv, true, &list) && count > 0 && count <= 4096) {
        ParticleGradient gradient = { .kind = list.kind, .keys = *list.keys };
        bool keyed = ecs_vec_count(list.keys) && box_particle_gradient_valid(&gradient);
        if (keyed) {
            box_particle_gradient_channels(&gradient, channels);
        }

        for (i = 0; i < count; i ++) {
            float t = count > 1 ? (float)i / (float)(count - 1) : 0.0f;
            *ecs_vec_append_t(NULL, result->ptr, rgb) = keyed ?
                box_particle_channels_color(channels, t) : (rgb){ 255, 255, 255 };
        }

        for (c = 0; c < 3 && keyed; c ++) {
            ecs_vec_fini_t(NULL, &channels[c].keys, CurveKey);
        }
    }
}

/** A gradient edit function: insert, move or erase a key of a list of a gradient member, on a
 * copy, and return the list after the edit as script text, which a member assignment takes.
 *
 * @param ctx The call context, the operation its context
 * @param argc Number of arguments
 * @param argv The entity, component, member and list, then the time to insert, the index and
 * time to move or the index to erase
 * @param result Receives the text, empty when there is no such list
 */
static void box_particle_gradient_edit_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    box_particle_edit_t op = (box_particle_edit_t)(intptr_t)ctx->ctx;
    box_curve_list_t list;
    char *text = NULL;
    (void)argc;
    if (box_particle_fn_list(ctx, argv, false, &list)) {
        ParticleGradient gradient = { .kind = list.kind,
            .keys = ecs_vec_copy_t(NULL, list.keys, ParticleGradientKey) };
        if (op == BoxParticleEditInsert) {
            box_particle_gradient_insert(&gradient, *(float*)argv[4].ptr);
        } else if (op == BoxParticleEditMove) {
            box_particle_gradient_move(&gradient, *(int32_t*)argv[4].ptr, *(float*)argv[5].ptr);
        } else {
            box_particle_gradient_erase(&gradient, *(int32_t*)argv[4].ptr);
        }

        text = ecs_ptr_to_expr(ctx->world, list.type, &gradient.keys);
        ecs_vec_fini_t(NULL, &gradient.keys, ParticleGradientKey);
    }

    *(char**)result->ptr = text ? text : ecs_os_strdup("");
}

/** The curve_default function: the value a curve member of a particle component has without
 * keys, see box_particle_curve_default.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The component and the member
 * @param result Receives the value
 */
static void box_particle_curve_default_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_id_t component = *(ecs_id_t*)argv[0].ptr;
    const char *member = box_std_arg_str(argv, 1);
    ecs_entity_t type = component && ecs_id_is_valid(ctx->world, component) ?
        ecs_get_typeid(ctx->world, component) : 0;
    (void)argc;
    *(float*)result->ptr = type && box_particle_has_member(ctx->world, type, member,
        ecs_id(ParticleCurve)) ? box_particle_curve_default(type, member) : 0.0f;
}

void box_particle_functions_init(
    ecs_world_t *world)
{
    ecs_entity_t string_t = ecs_id(ecs_string_t), entity_t = ecs_id(ecs_entity_t);
    ecs_entity_t id_t = ecs_id(ecs_id_t), f32_t = ecs_id(ecs_f32_t), i32_t = ecs_id(ecs_i32_t);
    ecs_entity_t scope = ecs_get_scope(world);
    ecs_function(world, {
        .name = "gradient_keys", .parent = scope,
        .return_type = flecs_script_vector_type(world, ecs_id(ParticleGradientKey)),
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }, { .name = "list", .type = string_t }
        },
        .callback = box_particle_gradient_keys_fn,
        .reactive = true
    });
    ecs_function(world, {
        .name = "gradient_samples", .parent = scope,
        .return_type = flecs_script_vector_type(world, ecs_id(rgb)),
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }, { .name = "list", .type = string_t },
            { .name = "count", .type = i32_t }
        },
        .callback = box_particle_gradient_samples_fn,
        .reactive = true
    });
    ecs_function(world, {
        .name = "gradient_insert", .parent = scope, .return_type = string_t,
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }, { .name = "list", .type = string_t },
            { .name = "time", .type = f32_t }
        },
        .callback = box_particle_gradient_edit_fn,
        .ctx = (void*)(intptr_t)BoxParticleEditInsert
    });
    ecs_function(world, {
        .name = "gradient_move", .parent = scope, .return_type = string_t,
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }, { .name = "list", .type = string_t },
            { .name = "index", .type = i32_t }, { .name = "time", .type = f32_t }
        },
        .callback = box_particle_gradient_edit_fn,
        .ctx = (void*)(intptr_t)BoxParticleEditMove
    });
    ecs_function(world, {
        .name = "gradient_erase", .parent = scope, .return_type = string_t,
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }, { .name = "list", .type = string_t },
            { .name = "index", .type = i32_t }
        },
        .callback = box_particle_gradient_edit_fn,
        .ctx = (void*)(intptr_t)BoxParticleEditErase
    });
    ecs_function(world, {
        .name = "curve_default", .parent = scope, .return_type = f32_t,
        .params = {{ .name = "component", .type = id_t }, { .name = "member", .type = string_t }},
        .callback = box_particle_curve_default_fn
    });
}
