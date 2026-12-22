/**
 * @file curve/functions.c
 * @brief The script functions of box.curve: the keys and samples of a curve member of a
 * component, and the edits an editor makes to its keys, returned as script text.
 */

#include "functions.h"
#include "../std/std.h"

/** The operation of an edit function, the context of its callback */
typedef enum box_curve_edit_t {
    BoxCurveEditInsert,     /**< Insert a key at a time with a value */
    BoxCurveEditMove,       /**< Move a key to a time and a value */
    BoxCurveEditErase       /**< Remove a key */
} box_curve_edit_t;

/** Find the list of keys the entity, component, member and list arguments of a function name.
 *
 * @param ctx The call context
 * @param argv The arguments, the entity, component, member and list first
 * @param read Whether to report the component as read, for a reactive function
 * @param out Receives the list
 * @return Whether the list exists
 */
static bool box_curve_fn_list(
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
        box_std_arg_str(argv, 3), ecs_id(CurveKey), out);
}

/** The keys function: the keys of a list of a curve member of a component of an entity.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, the component, the member and the list
 * @param result Receives the keys, none when there is no such list
 */
static void box_curve_keys_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    box_curve_list_t list;
    (void)argc;
    if (box_curve_fn_list(ctx, argv, true, &list)) {
        const CurveKey *keys = ecs_vec_first_t(list.keys, CurveKey);
        int32_t i, count = ecs_vec_count(list.keys);
        for (i = 0; i < count; i ++) {
            *ecs_vec_append_t(NULL, result->ptr, CurveKey) = keys[i];
        }
    }
}

/** The samples function: the values of a list of a curve member at evenly spaced times. A list
 * that box_curve_validate refuses has the fallback everywhere, as the engine draws it.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, component, member and list, the first and last time, the number of
 * samples and the value without keys
 * @param result Receives the samples, none when there is no such list
 */
static void box_curve_samples_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    box_curve_list_t list;
    float from = *(float*)argv[4].ptr, to = *(float*)argv[5].ptr;
    int32_t i, count = *(int32_t*)argv[6].ptr;
    float fallback = *(float*)argv[7].ptr;
    (void)argc;
    if (box_curve_fn_list(ctx, argv, true, &list) && count > 0 && count <= 4096) {
        Curve curve = { .kind = list.kind, .keys = *list.keys };
        char *problem = box_curve_validate(&curve);
        for (i = 0; i < count; i ++) {
            float f = count > 1 ? (float)i / (float)(count - 1) : 0.0f;
            float t = from + (to - from) * f;
            *ecs_vec_append_t(NULL, result->ptr, float) = problem ?
                fallback : box_curve_value(&curve, t, fallback);
        }

        ecs_os_free(problem);
    }
}

/** An edit function: insert, move or erase a key of a list of a curve member, on a copy, and
 * return the list after the edit as script text, which a member assignment takes.
 *
 * @param ctx The call context, the operation its context
 * @param argc Number of arguments
 * @param argv The entity, component, member and list, then the time and value to insert, the
 * index, time and value to move or the index to erase
 * @param result Receives the text, empty when there is no such list
 */
static void box_curve_edit_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    box_curve_edit_t op = (box_curve_edit_t)(intptr_t)ctx->ctx;
    box_curve_list_t list;
    char *text = NULL;
    (void)argc;
    if (box_curve_fn_list(ctx, argv, false, &list)) {
        Curve curve = { .kind = list.kind, .keys = ecs_vec_copy_t(NULL, list.keys, CurveKey) };
        if (op == BoxCurveEditInsert) {
            box_curve_insert(&curve, *(float*)argv[4].ptr, *(float*)argv[5].ptr);
        } else if (op == BoxCurveEditMove) {
            box_curve_move(&curve, *(int32_t*)argv[4].ptr, *(float*)argv[5].ptr,
                *(float*)argv[6].ptr);
        } else {
            box_curve_erase(&curve, *(int32_t*)argv[4].ptr);
        }

        text = ecs_ptr_to_expr(ctx->world, list.type, &curve.keys);
        ecs_vec_fini_t(NULL, &curve.keys, CurveKey);
    }

    *(char**)result->ptr = text ? text : ecs_os_strdup("");
}

void box_curve_functions_init(
    ecs_world_t *world)
{
    ecs_entity_t string_t = ecs_id(ecs_string_t), entity_t = ecs_id(ecs_entity_t);
    ecs_entity_t id_t = ecs_id(ecs_id_t), f32_t = ecs_id(ecs_f32_t), i32_t = ecs_id(ecs_i32_t);
    ecs_entity_t scope = ecs_get_scope(world);
    ecs_function(world, {
        .name = "keys", .parent = scope,
        .return_type = flecs_script_vector_type(world, ecs_id(CurveKey)),
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }, { .name = "list", .type = string_t }
        },
        .callback = box_curve_keys_fn,
        .reactive = true
    });
    ecs_function(world, {
        .name = "samples", .parent = scope,
        .return_type = flecs_script_vector_type(world, f32_t),
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }, { .name = "list", .type = string_t },
            { .name = "from", .type = f32_t }, { .name = "to", .type = f32_t },
            { .name = "count", .type = i32_t }, { .name = "fallback", .type = f32_t }
        },
        .callback = box_curve_samples_fn,
        .reactive = true
    });
    ecs_function(world, {
        .name = "insert", .parent = scope, .return_type = string_t,
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }, { .name = "list", .type = string_t },
            { .name = "time", .type = f32_t }, { .name = "value", .type = f32_t }
        },
        .callback = box_curve_edit_fn,
        .ctx = (void*)(intptr_t)BoxCurveEditInsert
    });
    ecs_function(world, {
        .name = "move", .parent = scope, .return_type = string_t,
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }, { .name = "list", .type = string_t },
            { .name = "index", .type = i32_t }, { .name = "time", .type = f32_t },
            { .name = "value", .type = f32_t }
        },
        .callback = box_curve_edit_fn,
        .ctx = (void*)(intptr_t)BoxCurveEditMove
    });
    ecs_function(world, {
        .name = "erase", .parent = scope, .return_type = string_t,
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }, { .name = "list", .type = string_t },
            { .name = "index", .type = i32_t }
        },
        .callback = box_curve_edit_fn,
        .ctx = (void*)(intptr_t)BoxCurveEditErase
    });
}
