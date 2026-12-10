/**
 * @file interaction/functions.c
 * @brief The script functions of box.interaction: the state of an entity, entering a state, and
 * the edits an editor makes to an Interaction, returned as its script text.
 */

#include "interaction.h"

/** Get the text of a string argument.
 *
 * @param argv The arguments
 * @param index Index of the argument
 * @return The text, "" for a NULL string
 */
static const char* box_interaction_arg_str(
    const ecs_value_t *argv,
    int32_t index)
{
    const char *str = *(const char**)argv[index].ptr;

    return str ? str : "";
}

/** The state function: the name of the state the Interaction of an entity is in.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity
 * @param result Receives the name, empty without an Interaction or states
 */
static void box_interaction_state_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    bool alive = e && ecs_is_alive(ctx->world, e);
    int32_t state = alive ? box_interaction_state(ctx->world, e) : -1;
    const Interaction *in = state >= 0 ? ecs_get(ctx->world, e, Interaction) : NULL;
    const char *name = in ? ecs_vec_get_t(&in->states, InteractionState, state)->name : NULL;
    (void)argc;
    if (alive) {
        ecs_function_read(ctx, e, ecs_id(Interaction));
        ecs_function_read(ctx, e, ecs_id(InteractionStatus));
    }

    *(char**)result->ptr = ecs_os_strdup(name ? name : "");
}

/** The go function: enter a state of the Interaction of an entity.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity and the name of the state, empty for the next one
 * @param result Receives whether it entered a state
 */
static void box_interaction_go_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(bool*)result->ptr = box_interaction_go(ctx->world, *(ecs_entity_t*)argv[0].ptr,
        box_interaction_arg_str(argv, 1));
}

/** Replace a NULL string by an empty one, which script text can hold.
 *
 * @param str The string
 */
static void box_interaction_fill_str(
    char **str)
{
    if (!*str) {
        *str = ecs_os_strdup("");
    }
}

/** Replace the NULL strings of a state by empty ones.
 *
 * @param s The state
 */
static void box_interaction_fill_state(
    InteractionState *s)
{
    int32_t i;
    box_interaction_fill_str(&s->name);
    for (i = 0; i < ecs_vec_count(&s->enable); i ++) {
        box_interaction_fill_str(&ecs_vec_get_t(&s->enable, InteractionEnable, i)->path);
    }

    for (i = 0; i < ecs_vec_count(&s->remove); i ++) {
        box_interaction_fill_str(&ecs_vec_get_t(&s->remove, InteractionRemove, i)->path);
    }

    for (i = 0; i < ecs_vec_count(&s->set); i ++) {
        InteractionSet *set = ecs_vec_get_t(&s->set, InteractionSet, i);
        box_interaction_fill_str(&set->path);
        box_interaction_fill_str(&set->member);
    }

    for (i = 0; i < ecs_vec_count(&s->send); i ++) {
        InteractionSend *send = ecs_vec_get_t(&s->send, InteractionSend, i);
        box_interaction_fill_str(&send->path);
        box_interaction_fill_str(&send->state);
    }

    for (i = 0; i < ecs_vec_count(&s->sounds); i ++) {
        InteractionSound *sound = ecs_vec_get_t(&s->sounds, InteractionSound, i);
        box_interaction_fill_str(&sound->path);
        box_interaction_fill_str(&sound->file);
    }
}

void box_interaction_fill(
    Interaction *in)
{
    int32_t i;
    box_interaction_fill_str(&in->initial);
    for (i = 0; i < ecs_vec_count(&in->triggers); i ++) {
        InteractionTrigger *t = ecs_vec_get_t(&in->triggers, InteractionTrigger, i);
        box_interaction_fill_str(&t->from);
        box_interaction_fill_str(&t->to);
    }

    for (i = 0; i < ecs_vec_count(&in->states); i ++) {
        box_interaction_fill_state(ecs_vec_get_t(&in->states, InteractionState, i));
    }
}

/** A copy of the Interaction of an entity, its own or the one it inherits.
 *
 * @param world The world
 * @param e The entity
 * @return The copy, NULL when the entity has none, freed with ecs_ptr_free
 */
static Interaction* box_interaction_copy(
    ecs_world_t *world,
    ecs_entity_t e)
{
    const Interaction *in = e && ecs_is_alive(world, e) ? ecs_get(world, e, Interaction) : NULL;
    Interaction *result = in ? ecs_ptr_new(world, ecs_id(Interaction)) : NULL;
    if (result) {
        ecs_ptr_copy(world, ecs_id(Interaction), result, in);
    }

    return result;
}

/** End an edit function: the text of the edited copy, or empty when the edit failed.
 *
 * @param world The world
 * @param copy The copy, freed
 * @param ok Whether the edit succeeded
 * @param result Receives the text
 */
static void box_interaction_edit_done(
    ecs_world_t *world,
    Interaction *copy,
    bool ok,
    ecs_value_t *result)
{
    char *text = NULL;
    if (copy && ok) {
        box_interaction_fill(copy);
        text = ecs_ptr_to_expr(world, ecs_id(Interaction), copy);
    }

    if (copy) {
        ecs_ptr_free(world, ecs_id(Interaction), copy);
    }

    *(char**)result->ptr = text ? text : ecs_os_strdup("");
}

/** Find a list of an Interaction by its member name: triggers and states, or a list of
 * effects of a state.
 *
 * @param in The Interaction
 * @param list The name: triggers, states, enable, remove, set, send or sounds
 * @param state The state of an effect list
 * @param type Receives the element type
 * @return The list, NULL when there is none
 */
static ecs_vec_t* box_interaction_list(
    Interaction *in,
    const char *list,
    int32_t state,
    ecs_entity_t *type)
{
    InteractionState *s = state >= 0 && state < ecs_vec_count(&in->states) ?
        ecs_vec_get_t(&in->states, InteractionState, state) : NULL;
    ecs_vec_t *result = NULL;
    *type = 0;
    if (!ecs_os_strcmp(list, "triggers")) {
        result = &in->triggers;
        *type = ecs_id(InteractionTrigger);
    } else if (!ecs_os_strcmp(list, "states")) {
        result = &in->states;
        *type = ecs_id(InteractionState);
    } else if (s && !ecs_os_strcmp(list, "enable")) {
        result = &s->enable;
        *type = ecs_id(InteractionEnable);
    } else if (s && !ecs_os_strcmp(list, "remove")) {
        result = &s->remove;
        *type = ecs_id(InteractionRemove);
    } else if (s && !ecs_os_strcmp(list, "set")) {
        result = &s->set;
        *type = ecs_id(InteractionSet);
    } else if (s && !ecs_os_strcmp(list, "send")) {
        result = &s->send;
        *type = ecs_id(InteractionSend);
    } else if (s && !ecs_os_strcmp(list, "sounds")) {
        result = &s->sounds;
        *type = ecs_id(InteractionSound);
    }

    return result;
}

/** Name a new state after its position, so no other state has its name.
 *
 * @param in The Interaction, with the new state as its last state
 * @return The name, freed by the caller
 */
static char* box_interaction_new_name(
    const Interaction *in)
{
    int32_t n = ecs_vec_count(&in->states) - 1;
    char *result = NULL;
    do {
        ecs_os_free(result);
        n ++;
        result = flecs_asprintf("state%d", n);
    } while (box_interaction_find(in, result) >= 0);

    return result;
}

/** The append function: the Interaction of an entity with an element added to a list.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, the name of the list and the state of an effect list
 * @param result Receives the text of the Interaction, empty when the list does not exist
 */
static void box_interaction_append_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    Interaction *copy = box_interaction_copy(world, *(ecs_entity_t*)argv[0].ptr);
    ecs_entity_t type = 0;
    ecs_vec_t *list = copy ? box_interaction_list(copy,
        box_interaction_arg_str(argv, 1), *(int32_t*)argv[2].ptr, &type) : NULL;
    const ecs_type_info_t *ti = type ? ecs_get_type_info(world, type) : NULL;
    void *elem = ti ? ecs_vec_append(NULL, list, ti->size) : NULL;
    (void)argc;
    if (elem) {
        ti->hooks.ctor(elem, 1, ti);
    }

    if (elem && type == ecs_id(InteractionState)) {
        ((InteractionState*)elem)->name = box_interaction_new_name(copy);
    } else if (elem && type == ecs_id(InteractionEnable)) {
        ((InteractionEnable*)elem)->enabled = true;
    }

    box_interaction_edit_done(world, copy, elem != NULL, result);
}

/** The erase function: the Interaction of an entity with an element removed from a list.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, the name of the list, the state of an effect list and the index
 * @param result Receives the text of the Interaction, empty when the element does not exist
 */
static void box_interaction_erase_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    Interaction *copy = box_interaction_copy(world, *(ecs_entity_t*)argv[0].ptr);
    ecs_entity_t type = 0;
    ecs_vec_t *list = copy ? box_interaction_list(copy,
        box_interaction_arg_str(argv, 1), *(int32_t*)argv[2].ptr, &type) : NULL;
    int32_t index = *(int32_t*)argv[3].ptr;
    const ecs_type_info_t *ti = type ? ecs_get_type_info(world, type) : NULL;
    bool ok = ti && index >= 0 && index < ecs_vec_count(list);
    (void)argc;
    if (ok) {
        void *elem = ecs_vec_get(list, ti->size, index);
        int32_t after = ecs_vec_count(list) - index - 1;
        ti->hooks.dtor(elem, 1, ti);
        ecs_os_memmove(elem, ECS_OFFSET(elem, ti->size), after * ti->size);
        ecs_vec_remove_last(list);
    }

    box_interaction_edit_done(world, copy, ok, result);
}

/** Find the set effect of a list that sets a whole component of a target.
 *
 * @param list The set effects
 * @param target The target
 * @param path The path below the target, NULL for none
 * @param component The component
 * @return Its index, -1 for none
 */
static int32_t box_interaction_set_find(
    const ecs_vec_t *list,
    ecs_entity_t target,
    const char *path,
    ecs_entity_t component)
{
    const InteractionSet *sets = ecs_vec_first_t(list, InteractionSet);
    int32_t i, count = ecs_vec_count(list);
    int32_t result = -1;
    for (i = 0; i < count && result < 0; i ++) {
        bool same_path = !ecs_os_strcmp(sets[i].path ? sets[i].path : "", path ? path : "");
        if (sets[i].target == target && same_path && (!sets[i].member || !sets[i].member[0]) &&
            (sets[i].component ? sets[i].component : sets[i].value.type) == component)
        {
            result = i;
        }
    }

    return result;
}

/** The name an effect path uses for a descendant: its own name, or for a child an instance
 * spawned from a child of its prefab, the name of that prefab child.
 *
 * @param world The world
 * @param e The descendant
 * @return The name, NULL when it has none
 */
static const char* box_interaction_step_name(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const char *result = ecs_get_name(world, e);
    ecs_entity_t base;
    int32_t i;
    for (i = 0; !result && (base = ecs_get_target(world, e, EcsIsA, i)); i ++) {
        result = ecs_get_name(world, base);
    }

    return result;
}

/** The path of a descendant relative to an entity, in names an effect path resolves.
 *
 * @param world The world
 * @param e The entity
 * @param target The descendant
 * @return The path, NULL when the target is no descendant or a step has no name
 */
static char* box_interaction_rel_path(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t target)
{
    const char *names[BOX_INTERACTION_PATH_MAX];
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    ecs_entity_t cur = target;
    int32_t i, count = 0;
    bool ok = true;
    for (; cur && cur != e && ok; cur = ecs_get_parent(world, cur)) {
        names[count] = box_interaction_step_name(world, cur);
        ok = names[count] != NULL && count + 1 < BOX_INTERACTION_PATH_MAX;
        count ++;
    }

    ok = ok && cur == e && count > 0;
    for (i = count - 1; ok && i >= 0; i --) {
        ecs_strbuf_appendstr(&buf, names[i]);
        if (i) {
            ecs_strbuf_appendch(&buf, '.');
        }
    }

    if (!ok) {
        ecs_strbuf_reset(&buf);
    }

    return ok ? ecs_strbuf_get(&buf) : NULL;
}

/** The capture function: the Interaction of an entity with the value a component of a target
 * has now in the set effects of a state, as an editor captures a pose.
 *
 * An effect that sets the whole component of that target gets the value, else one is added. A
 * descendant of the entity is named by its path, so instances of a prefab find their own.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, the index of the state, the target and the component
 * @param result Receives the text of the Interaction, empty when the state, target or
 * component does not exist
 */
static void box_interaction_capture_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    int32_t state = *(int32_t*)argv[1].ptr;
    ecs_entity_t target = *(ecs_entity_t*)argv[2].ptr;
    ecs_id_t component = *(ecs_id_t*)argv[3].ptr;
    Interaction *copy = box_interaction_copy(world, e);
    const void *current = copy && target && ecs_is_alive(world, target) && component &&
        ecs_id_is_valid(world, component) && ecs_get_typeid(world, component) == component ?
        ecs_get_id(world, target, component) : NULL;
    bool ok = current && state >= 0 && state < ecs_vec_count(&copy->states);
    const ecs_type_info_t *ti = ecs_get_type_info(world, ecs_id(InteractionSet));
    ecs_vec_t *list = ok ? &ecs_vec_get_t(&copy->states, InteractionState, state)->set : NULL;
    char *path = ok && target != e ? box_interaction_rel_path(world, e, target) : NULL;
    InteractionSet *set = NULL;
    (void)argc;
    if (ok) {
        target = target == e || path ? 0 : target;
        int32_t found = box_interaction_set_find(list, target, path, component);
        set = found >= 0 ? ecs_vec_get_t(list, InteractionSet, found) : NULL;
    }

    if (ok && !set) {
        set = ecs_vec_append(NULL, list, ti->size);
        ti->hooks.ctor(set, 1, ti);
        set->target = target;
        set->path = path;
        path = NULL;
    }

    if (ok) {
        ecs_value_set(world, &set->value, component, current);
    }

    ecs_os_free(path);
    box_interaction_edit_done(world, copy, ok, result);
}

/** Write the value a target has now into a set effect: the whole component, or the member the
 * effect sets, as a value of the type of that member.
 *
 * @param world The world
 * @param e The entity of the interaction
 * @param set The effect
 * @return Whether the target, component and member exist
 */
static bool box_interaction_set_capture(
    ecs_world_t *world,
    ecs_entity_t e,
    InteractionSet *set)
{
    ecs_world_t *real = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world));
    ecs_entity_t t = box_interaction_target(world, e, set->target, set->path);
    ecs_entity_t component = set->component ? set->component : set->value.type;
    const void *current = t && component && ecs_id_is_valid(world, component) &&
        ecs_get_typeid(world, component) == component ? ecs_get_id(world, t, component) : NULL;
    bool result = current != NULL;
    if (result && set->member && set->member[0]) {
        ecs_meta_cursor_t cur = ecs_meta_cursor(real, component, ECS_CONST_CAST(void*, current));
        result = !ecs_meta_push(&cur) && !ecs_meta_try_dotmember(&cur, set->member);
        if (result) {
            ecs_value_set(real, &set->value, ecs_meta_get_type(&cur), ecs_meta_get_ptr(&cur));
        }
    } else if (result) {
        ecs_value_set(real, &set->value, component, current);
    }

    return result;
}

/** The recapture function: the Interaction of an entity with a set effect of a state, or every
 * set effect of it, holding the value its target has now.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, the index of the state and of the effect, -1 for every effect
 * @param result Receives the text of the Interaction, empty when the state or effect does not
 * exist, or the effect names no target, component or member that exists
 */
static void box_interaction_recapture_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    int32_t i, state = *(int32_t*)argv[1].ptr, index = *(int32_t*)argv[2].ptr;
    Interaction *copy = box_interaction_copy(world, e);
    bool ok = copy && state >= 0 && state < ecs_vec_count(&copy->states);
    ecs_vec_t *list = ok ? &ecs_vec_get_t(&copy->states, InteractionState, state)->set : NULL;
    (void)argc;
    ok = ok && index < ecs_vec_count(list);
    for (i = 0; ok && i < ecs_vec_count(list); i ++) {
        if (index < 0 || i == index) {
            bool captured = box_interaction_set_capture(
                world, e, ecs_vec_get_t(list, InteractionSet, i));
            ok = captured || index < 0;
        }
    }

    box_interaction_edit_done(world, copy, ok, result);
}

/** The value_type function: the type the value of a set effect holds: the type of the member
 * it sets, the component it sets, or without a component the type of its value.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, the index of the state and of the effect
 * @param result Receives the type, 0 when the effect does not exist or names no type
 */
static void box_interaction_value_type_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(ctx->world));
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    int32_t state = *(int32_t*)argv[1].ptr, index = *(int32_t*)argv[2].ptr;
    bool alive = e && ecs_is_alive(world, e);
    const Interaction *in = alive ? ecs_get(world, e, Interaction) : NULL;
    const InteractionState *s = in && state >= 0 && state < ecs_vec_count(&in->states) ?
        ecs_vec_get_t(&in->states, InteractionState, state) : NULL;
    const InteractionSet *set = s && index >= 0 && index < ecs_vec_count(&s->set) ?
        ecs_vec_get_t(&s->set, InteractionSet, index) : NULL;
    ecs_entity_t component = set ? set->component : 0;
    ecs_entity_t type = set && !component ? set->value.type : 0;
    (void)argc;
    if (alive) {
        ecs_function_read(ctx, e, ecs_id(Interaction));
    }

    if (component && ecs_is_valid(world, component) && ecs_has(world, component, EcsType)) {
        type = component;
    }

    if (type == component && type && set->member && set->member[0]) {
        void *value = ecs_ptr_new(world, component);
        ecs_meta_cursor_t cur = ecs_meta_cursor(world, component, value);
        int level = ecs_log_set_level(-4);
        type = !ecs_meta_push(&cur) && !ecs_meta_try_dotmember(&cur, set->member) ?
            ecs_meta_get_type(&cur) : 0;
        ecs_log_set_level(level);
        ecs_ptr_free(world, component, value);
    }

    *(ecs_entity_t*)result->ptr = type;
}

void box_interaction_functions_init(
    ecs_world_t *world)
{
    ecs_entity_t string_t = ecs_id(ecs_string_t), entity_t = ecs_id(ecs_entity_t);
    ecs_function(world, {
        .name = "state", .return_type = string_t,
        .params = {{ .name = "entity", .type = entity_t }},
        .callback = box_interaction_state_fn,
        .reactive = true
    });
    ecs_function(world, {
        .name = "go", .return_type = ecs_id(ecs_bool_t),
        .params = {{ .name = "entity", .type = entity_t }, { .name = "state", .type = string_t }},
        .callback = box_interaction_go_fn
    });
    ecs_function(world, {
        .name = "capture", .return_type = string_t,
        .params = {
            { .name = "entity", .type = entity_t },
            { .name = "state", .type = ecs_id(ecs_i32_t) },
            { .name = "target", .type = entity_t },
            { .name = "component", .type = ecs_id(ecs_id_t) }
        },
        .callback = box_interaction_capture_fn
    });
    ecs_function(world, {
        .name = "recapture", .return_type = string_t,
        .params = {
            { .name = "entity", .type = entity_t },
            { .name = "state", .type = ecs_id(ecs_i32_t) },
            { .name = "index", .type = ecs_id(ecs_i32_t) }
        },
        .callback = box_interaction_recapture_fn
    });
    ecs_function(world, {
        .name = "value_type", .return_type = entity_t,
        .params = {
            { .name = "entity", .type = entity_t },
            { .name = "state", .type = ecs_id(ecs_i32_t) },
            { .name = "index", .type = ecs_id(ecs_i32_t) }
        },
        .callback = box_interaction_value_type_fn,
        .reactive = true
    });
    ecs_function(world, {
        .name = "append", .return_type = string_t,
        .params = {
            { .name = "entity", .type = entity_t },
            { .name = "list", .type = string_t },
            { .name = "state", .type = ecs_id(ecs_i32_t) }
        },
        .callback = box_interaction_append_fn
    });
    ecs_function(world, {
        .name = "erase", .return_type = string_t,
        .params = {
            { .name = "entity", .type = entity_t },
            { .name = "list", .type = string_t },
            { .name = "state", .type = ecs_id(ecs_i32_t) },
            { .name = "index", .type = ecs_id(ecs_i32_t) }
        },
        .callback = box_interaction_erase_fn
    });
}
