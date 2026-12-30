/**
 * @file controllers/controllers.c
 * @brief Registers the box.controllers module: the controller components, actions and systems.
 */

#define BOX_CONTROLLERS_IMPL
#include "controllers.h"
#include "../transform/transform.h"

ECS_COMPONENT_DECLARE(ControllerActionMap);
ECS_TAG_DECLARE(Climbable);
ECS_TAG_DECLARE(TriangleCollider);
ECS_TAG_DECLARE(Vessel);
ECS_TAG_DECLARE(VesselRouteBound);
ECS_COMPONENT_DECLARE(ControllerRest);
ECS_COMPONENT_DECLARE(ControllerScratch);

const box_controller_action_t box_controller_actions[BoxControllerActionCount] = {
    [BoxControllerForward] = { "Forward",
        { "Move the camera forward", "Walk forward" }, KeyW, KeyNone },
    [BoxControllerBack] = { "Back",
        { "Move the camera back", "Walk back" }, KeyS, KeyNone },
    [BoxControllerLeft] = { "Left",
        { "Move the camera left", "Walk left" }, KeyA, KeyNone },
    [BoxControllerRight] = { "Right",
        { "Move the camera right", "Walk right" }, KeyD, KeyNone },
    [BoxControllerUp] = { "Up",
        { "Move the camera up", "Move up in free flight" }, KeyE, KeyNone },
    [BoxControllerDown] = { "Down",
        { "Move the camera down", "Move down in free flight" }, KeyQ, KeyNone },
    [BoxControllerFast] = { "Fast",
        { "Move the camera faster while held", "Run, or fly faster, while held" },
        KeyShiftLeft, KeyShiftRight },
    [BoxControllerLook] = { "Look",
        { "Turn the camera with the cursor while held", "Turn with the cursor while held" },
        KeyMouseRight, KeyNone },
    [BoxControllerTurnLeft] = { "TurnLeft",
        { "Turn the camera left while held", "Turn left while held" }, KeyLeft, KeyNone },
    [BoxControllerTurnRight] = { "TurnRight",
        { "Turn the camera right while held", "Turn right while held" }, KeyRight, KeyNone },
    [BoxControllerTurnUp] = { "TurnUp",
        { "Turn the camera up while held", "Look up while held" }, KeyUp, KeyNone },
    [BoxControllerTurnDown] = { "TurnDown",
        { "Turn the camera down while held", "Look down while held" }, KeyDown, KeyNone },
    [BoxControllerCapture] = { "Capture",
        { "Capture the cursor to turn the camera with it, with turn.capture",
          "Capture the cursor to turn with it, with turn.capture" }, KeyMouseLeft, KeyNone },
    [BoxControllerRelease] = { "Release",
        { "Release the captured cursor", "Release the captured cursor" }, KeyEscape, KeyNone },
    [BoxControllerJump] = { "Jump",
        { NULL, "Jump from the ground" }, KeySpace, KeyNone },
    [BoxControllerCrouch] = { "Crouch",
        { NULL, "Lower the eye and walk slower while held" }, KeyCtrlLeft, KeyNone },
    [BoxControllerFly] = { "Fly",
        { NULL, "Toggle free flight" }, KeyF, KeyNone },
    [BoxControllerUse] = { "Use",
        { NULL, "Take a seat near it, or get out" }, KeyE, KeyNone },
    [BoxControllerAutomatic] = { "Automatic",
        { NULL, "Shift automatically or by hand in a seat" }, KeyNone, KeyNone },
    [BoxControllerBoost] = { "Boost",
        { NULL, "Boost in a seat while held" }, KeyNone, KeyNone },
    [BoxControllerGrab] = { "Grab",
        { NULL, "Pick up a body or put it down" }, KeyNone, KeyNone },
    [BoxControllerThrow] = { "Throw",
        { NULL, "Charge while held, then throw the body" }, KeyNone, KeyNone },
    [BoxControllerYawLeft] = { "YawLeft",
        { NULL, "Rudder to the left in a seat while held" }, KeyNone, KeyNone },
    [BoxControllerYawRight] = { "YawRight",
        { NULL, "Rudder to the right in a seat while held" }, KeyNone, KeyNone }
};

/** The component of a kind of controller and where it holds the scope of its actions */
typedef struct box_controller_component_t {
    box_controller_kind_t kind; /**< The kind */
    ecs_size_t size;            /**< Size of the component */
    int32_t actions;            /**< Offset of the scope of the actions in the component */
    int32_t turn;               /**< Offset of the ControllerTurn in the component, -1 without */
} box_controller_component_t;

/** The components of the kinds of controller, indexed by box_controller_kind_t */
static const box_controller_component_t box_controller_components[BoxControllerKindCount] = {
    [BoxControllerCamera] = { BoxControllerCamera, ECS_SIZEOF(CameraController),
        (int32_t)offsetof(CameraController, actions),
        (int32_t)offsetof(CameraController, turn) },
    [BoxControllerFirstPerson] = { BoxControllerFirstPerson, ECS_SIZEOF(FirstPersonController),
        (int32_t)offsetof(FirstPersonController, actions),
        (int32_t)offsetof(FirstPersonController, turn) },
    [BoxControllerVessel] = { BoxControllerVessel, ECS_SIZEOF(VesselSeat),
        (int32_t)offsetof(VesselSeat, actions), -1 }
};

/* The actions of every kind fit the action arrays of a map */
typedef char box_controller_actions_check_t[
    (int32_t)BoxVesselActionCount <= BOX_CONTROLLER_ACTIONS_MAX &&
    (int32_t)BoxControllerActionCount <= BOX_CONTROLLER_ACTIONS_MAX ? 1 : -1];

void box_controller_actions_create(
    ecs_world_t *world,
    const char *name,
    box_controller_kind_t kind,
    int32_t count,
    box_controller_map_t *map)
{
    ecs_entity_t scope = ecs_entity(world, { .name = name });
    int32_t i;
    map->scope = scope;
    map->table = kind == BoxControllerVessel ? box_vessel_actions : box_controller_actions;
    map->count = count;
    for (i = 0; i < count; i ++) {
        const box_controller_action_t *a = &map->table[i];
        ecs_entity_t action = ecs_entity(world, { .name = a->name, .parent = scope });
        ecs_entity_t alt = 0;
        ecs_set(world, action, Action, {
            .description = ECS_CONST_CAST(char*, a->description[kind])
        });
        ecs_set(world, action, Binding, { .key = a->key });
        if (a->alt != KeyNone) {
            alt = ecs_entity(world, { .name = box_input_key_name(a->alt), .parent = action });
            ecs_set(world, alt, Binding, { .key = a->alt });
            ecs_enable(world, alt, false);
        }

        ecs_enable(world, action, false);
        map->actions[i] = action;
        map->alts[i] = alt;
    }
}

/** Enable or disable the default actions of a kind of controller and their child bindings,
 * releasing their state.
 *
 * @param world The world
 * @param map The default actions
 * @param enabled Whether the actions bind
 */
static void box_controller_actions_enable(
    ecs_world_t *world,
    const box_controller_map_t *map,
    bool enabled)
{
    int32_t i;
    for (i = 0; i < map->count; i ++) {
        ActionState *state = ecs_is_alive(world, map->actions[i])
            ? ecs_get_mut(world, map->actions[i], ActionState)
            : NULL;
        if (state) {
            ecs_os_zeromem(state);
            ecs_enable(world, map->actions[i], enabled);
        }

        if (map->alts[i] && ecs_is_alive(world, map->alts[i])) {
            ecs_enable(world, map->alts[i], enabled);
        }
    }
}

/** Find the state of an action of a controller.
 *
 * @param world The world
 * @param map The default actions of the kind of controller
 * @param scope Scope of the actions of the controller
 * @param id The action
 * @return The state of the action, NULL when the scope has no such action
 */
static const ActionState* box_controller_action_state(
    ecs_world_t *world,
    const box_controller_map_t *map,
    ecs_entity_t scope,
    box_controller_action_id_t id)
{
    ecs_entity_t action = scope == map->scope
        ? map->actions[id]
        : (scope ? ecs_lookup_child(world, scope, map->table[id].name) : 0);

    return action && ecs_is_alive(world, action) ? ecs_get(world, action, ActionState) : NULL;
}

void box_controller_read(
    ecs_world_t *world,
    const box_controller_map_t *map,
    ecs_entity_t scope,
    box_controller_input_t *out)
{
    int32_t i;
    const Input *input = ecs_singleton_get(world, Input);
    ecs_os_zeromem(out);
    out->scope = scope;
    out->wheel = input ? input->mouse.scroll[1] : 0;
    if (input) {
        out->motion[0] = input->mouse.delta[0];
        out->motion[1] = input->mouse.delta[1];
        out->captured = input->mouse.captured;
    }

    for (i = 0; i < map->count; i ++) {
        const ActionState *state = box_controller_action_state(world, map, scope, i);
        if (!state) {
            continue;
        }

        out->held[i] = state->down;
        out->pressed[i] = state->pressed;
        if (i == BoxControllerLook) {
            out->look[0] = state->delta[0];
            out->look[1] = state->delta[1];
        }
    }
}

/** Enable the default actions of a kind of controller while a controller of the kind uses them,
 * else disable them.
 *
 * Capture of a controller with turn.capture captures the cursor and Release releases it, as does
 * the last such controller of the kind going away.
 *
 * @param it Iterator over the controller component, whose context is its
 * box_controller_component_t
 */
static void BoxControllerActionsActivate(
    ecs_iter_t *it)
{
    const box_controller_component_t *c = it->ctx;
    ControllerActionMap *maps = ecs_singleton_get_mut(it->world, ControllerActionMap);
    box_controller_map_t *map = &maps->maps[c->kind];
    Input *input = ecs_singleton_get_mut(it->world, Input);
    bool used = false, capture = false, release = false, capturing = false;
    int32_t i;
    while (ecs_iter_next(it)) {
        const void *values = ecs_field_w_size(it, (size_t)c->size, 0);
        for (i = 0; i < it->count; i ++) {
            const void *value = ECS_ELEM(values, c->size, i);
            const ecs_entity_t *scope = ECS_OFFSET(value, c->actions);
            const ControllerTurn *turn = c->turn >= 0 ? ECS_OFFSET(value, c->turn) : NULL;
            const ActionState *state;
            used = used || *scope == map->scope;
            if (!turn || !turn->capture) {
                continue;
            }

            capturing = true;
            state = box_controller_action_state(it->world, map, *scope, BoxControllerCapture);
            capture = capture || (state && state->pressed);
            state = box_controller_action_state(it->world, map, *scope, BoxControllerRelease);
            release = release || (state && state->pressed);
        }
    }

    if (used != map->active) {
        box_controller_actions_enable(it->world, map, used);
    }

    map->active = used;
    if (input && (capturing || map->capturing)) {
        if (!capturing || release) {
            input->capture = false;
        } else if (capture) {
            input->capture = true;
        }
    }

    map->capturing = capturing;
}

/** Construct controller scratch with initialized vectors.
 *
 * @param ptr The scratch
 * @param count Number of scratch values
 * @param ti Type info
 */
static void box_controller_scratch_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    ControllerScratch *s = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        s[i] = (ControllerScratch){0};
        ecs_vec_init_t(NULL, &s[i].found, box_spatial_shape_t, 0);
        ecs_vec_init_t(NULL, &s[i].contacts, box_collide_face_t, 0);
        ecs_map_init(&s[i].meshes, NULL);
    }
}

/** Drop the faces of the meshes no shape has used for a while.
 *
 * @param it Iterator of the system, which has no terms
 */
static void BoxControllerMeshesPrune(
    ecs_iter_t *it)
{
    ControllerScratch *scratch = ecs_singleton_get_mut(it->world, ControllerScratch);
    if (scratch) {
        box_collider_meshes_prune(it->world, scratch);
    }
}

/** Free the vectors of controller scratch and the faces of its meshes.
 *
 * @param ptr The scratch
 * @param count Number of scratch values
 * @param ti Type info
 */
static void box_controller_scratch_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    ControllerScratch *s = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_vec_fini_t(NULL, &s[i].found, box_spatial_shape_t);
        ecs_vec_fini_t(NULL, &s[i].contacts, box_collide_face_t);
        box_collider_meshes_fini(&s[i]);
    }
}

/** Free the default action scope a controller constructor reads.
 *
 * @param ctx The scope
 */
static void box_controllers_scope_free(
    void *ctx)
{
    ecs_os_free(ctx);
}

/** Make the constructor of a controller use a scope as its default actions.
 *
 * @param world The world
 * @param component The controller component
 * @param ctor The constructor
 * @param scope The scope of the default actions
 */
static void box_controllers_ctor(
    ecs_world_t *world,
    ecs_entity_t component,
    ecs_xtor_t ctor,
    ecs_entity_t scope)
{
    ecs_entity_t *ctx = ecs_os_malloc_t(ecs_entity_t);
    *ctx = scope;
    ecs_set_hooks_id(world, component, &(ecs_type_hooks_t){
        .ctor = ctor,
        .ctx = ctx,
        .ctx_free = box_controllers_scope_free
    });
}

/** Script function box.controllers.viewpoint: the world transform an entity views from, where
 * its controller puts it, with the eye of a first person controller above its feet.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity
 * @param result Receives the WorldTransform
 */
static void box_controller_viewpoint_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    WorldTransform *out = result->ptr;
    WorldTransform parent;
    const Position *p = NULL;
    Position eye;
    vec3 offset, moved;
    (void)argc;
    box_transform_world_read(ctx, e, out);
    if (!e || !ecs_is_alive(world, e) || ecs_has_id(world, e, ManualTransform)) {
        goto done;
    }

    p = ecs_get(world, e, Position);
    if (p && box_first_person_eye(world, e, &eye)) {
        box_transform_world_read(ctx, ecs_get_parent(world, e), &parent);
        offset[0] = (float)(eye.x - p->x);
        offset[1] = (float)(eye.y - p->y);
        offset[2] = (float)(eye.z - p->z);
        glm_mat3_mulv(parent.basis, offset, moved);
        out->position[0] += (double)moved[0];
        out->position[1] += (double)moved[1];
        out->position[2] += (double)moved[2];
    }

done:
    return;
}

void BoxControllersImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxControllers);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxInput);
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxPhysics);

    ECS_TAG_DEFINE(world, Climbable);
    ecs_add_pair(world, Climbable, EcsOnInstantiate, EcsInherit);
    ECS_TAG_DEFINE(world, TriangleCollider);
    ecs_add_pair(world, TriangleCollider, EcsOnInstantiate, EcsInherit);

    ECS_COMPONENT_DEFINE(world, ControllerRest);
    ecs_set_hooks(world, ControllerRest, { .ctor = flecs_default_ctor });
    ECS_COMPONENT_DEFINE(world, ControllerScratch);
    ecs_set_hooks(world, ControllerScratch, {
        .ctor = box_controller_scratch_ctor,
        .dtor = box_controller_scratch_dtor,
        .flags = ECS_TYPE_HOOK_COPY_ILLEGAL | ECS_TYPE_HOOK_MOVE_ILLEGAL
    });
    ecs_singleton_add(world, ControllerScratch);
    ECS_META_COMPONENT(world, ControllerTurn);
    ECS_META_COMPONENT(world, CameraController);
    ECS_META_COMPONENT(world, FirstPersonController);
    ECS_META_COMPONENT(world, DriveSeat);
    ecs_set_hooks(world, DriveSeat, { .ctor = box_drive_seat_ctor });
    ecs_add_pair(world, ecs_id(DriveSeat), EcsWith, ecs_id(DriveControls));
    ECS_META_COMPONENT(world, Grabber);
    ecs_set_hooks(world, Grabber, { .ctor = box_grabber_ctor });
    ECS_COMPONENT_DEFINE(world, ControllerActionMap);
    ecs_set_hooks(world, ControllerActionMap, {
        .ctor = flecs_default_ctor,
        .flags = ECS_TYPE_HOOK_COPY_ILLEGAL | ECS_TYPE_HOOK_MOVE_ILLEGAL
    });
    ecs_add_pair(world, ecs_id(CameraController), EcsWith, ecs_id(Position));
    ecs_add_pair(world, ecs_id(CameraController), EcsWith, ecs_id(Rotation));
    ecs_add_pair(world, ecs_id(FirstPersonController), EcsWith, ecs_id(Position));
    ecs_add_pair(world, ecs_id(FirstPersonController), EcsWith, ecs_id(Rotation));
    ecs_add_pair(world, ecs_id(FirstPersonController), EcsWith, ecs_id(ControllerRest));

    ControllerActionMap *maps = ecs_singleton_ensure(world, ControllerActionMap);
    box_controller_map_t *camera = &maps->maps[BoxControllerCamera];
    box_controller_map_t *first_person = &maps->maps[BoxControllerFirstPerson];
    box_controller_actions_create(world, "camera", BoxControllerCamera, BoxControllerJump, camera);
    box_controller_actions_create(world, "first_person", BoxControllerFirstPerson,
        BoxControllerActionCount, first_person);
    box_controllers_ctor(world, ecs_id(CameraController), box_camera_controller_ctor,
        camera->scope);
    box_controllers_ctor(world, ecs_id(FirstPersonController), box_first_person_controller_ctor,
        first_person->scope);

    ecs_function(world, {
        .name = "viewpoint",
        .return_type = ecs_id(WorldTransform),
        .params = {{ "entity", ecs_id(ecs_entity_t) }},
        .callback = box_controller_viewpoint_function
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "CameraActionsActivate" }),
        .phase = EcsPreFrame,
        .query.terms = {{ .id = ecs_id(CameraController), .inout = EcsIn }},
        .run = BoxControllerActionsActivate,
        .ctx = ECS_CONST_CAST(box_controller_component_t*,
            &box_controller_components[BoxControllerCamera]),
        .immediate = true
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "FirstPersonActionsActivate" }),
        .phase = EcsPreFrame,
        .query.terms = {{ .id = ecs_id(FirstPersonController), .inout = EcsIn }},
        .run = BoxControllerActionsActivate,
        .ctx = ECS_CONST_CAST(box_controller_component_t*,
            &box_controller_components[BoxControllerFirstPerson]),
        .immediate = true
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "CameraControllerUpdate" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(CameraController), .inout = EcsInOut },
            { .id = ecs_id(Position), .inout = EcsInOut },
            { .id = ecs_id(Rotation), .inout = EcsInOut }
        },
        .callback = BoxCameraControllerUpdate
    });

    ECS_META_COMPONENT(world, VesselMode);
    ECS_META_COMPONENT(world, VesselStatus);
    ecs_add_id(world, ecs_id(VesselStatus), RuntimeState);
    ecs_add_id(world, ecs_id(VesselStatus), GameState);
    ECS_META_COMPONENT(world, VesselControls);
    ecs_add_id(world, ecs_id(VesselControls), RuntimeState);
    ecs_add_id(world, ecs_id(VesselControls), GameState);
    ECS_META_COMPONENT(world, VesselDrive);
    ecs_set_hooks(world, VesselDrive, { .ctor = box_vessel_drive_ctor });
    ECS_META_COMPONENT(world, VesselRoute);
    ecs_set_hooks(world, VesselRoute, { .ctor = box_vessel_route_ctor });
    ECS_TAG_DEFINE(world, VesselRouteBound);
    ECS_META_COMPONENT(world, VesselSway);
    ECS_META_COMPONENT(world, VesselHull);
    ECS_META_COMPONENT(world, VesselSeat);
    ECS_META_COMPONENT(world, VesselAxis);
    ECS_META_COMPONENT(world, VesselLinkage);
    ecs_add_pair(world, ecs_id(VesselLinkage), EcsWith, ecs_id(Rotation));
    ecs_add_pair(world, ecs_id(VesselLinkage), EcsWith, DynamicTransform);
    ECS_TAG_DEFINE(world, Vessel);
    ecs_add_pair(world, Vessel, EcsWith, ecs_id(VesselDrive));
    ecs_add_pair(world, Vessel, EcsWith, ecs_id(VesselControls));
    ecs_add_pair(world, Vessel, EcsWith, ecs_id(VesselStatus));
    ecs_add_pair(world, Vessel, EcsWith, ecs_id(Position));
    ecs_add_pair(world, Vessel, EcsWith, ecs_id(Rotation));
    ecs_add_pair(world, Vessel, EcsWith, DynamicTransform);

    box_controller_map_t *vessel = &maps->maps[BoxControllerVessel];
    box_controller_actions_create(world, "vessel", BoxControllerVessel, BoxVesselActionCount,
        vessel);
    box_controllers_ctor(world, ecs_id(VesselSeat), box_vessel_seat_ctor, vessel->scope);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "VesselActionsActivate" }),
        .phase = EcsPreFrame,
        .query.terms = {{ .id = ecs_id(VesselSeat), .inout = EcsIn }},
        .run = BoxControllerActionsActivate,
        .ctx = ECS_CONST_CAST(box_controller_component_t*,
            &box_controller_components[BoxControllerVessel]),
        .immediate = true
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "VesselUpdate" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(VesselDrive), .inout = EcsIn },
            { .id = ecs_id(VesselControls), .inout = EcsInOut },
            { .id = ecs_id(VesselStatus), .inout = EcsInOut },
            { .id = ecs_id(Position), .inout = EcsInOut },
            { .id = ecs_id(Rotation), .inout = EcsInOut },
            { .id = ecs_id(VesselRoute), .oper = EcsOptional, .inout = EcsIn },
            { .id = ecs_id(VesselSway), .oper = EcsOptional, .inout = EcsIn },
            { .id = ecs_id(VesselHull), .oper = EcsOptional, .inout = EcsIn },
            { .id = ecs_id(VesselSeat), .oper = EcsOptional, .inout = EcsIn },
            { .id = VesselRouteBound, .oper = EcsOptional, .inout = EcsInOutNone },
            { .id = Vessel }
        },
        .callback = BoxVesselUpdate
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "VesselLinkages" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(VesselLinkage), .inout = EcsIn },
            { .id = ecs_id(Rotation), .inout = EcsInOut }
        },
        .callback = BoxVesselLinkages
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "DriveSeatRelease" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(DriveSeat), .inout = EcsInOut },
            { .id = ecs_id(DriveControls), .inout = EcsInOut }
        },
        .callback = BoxDriveSeatRelease
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "FirstPersonControllerUpdate" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(FirstPersonController), .inout = EcsInOut },
            { .id = ecs_id(Position), .inout = EcsInOut },
            { .id = ecs_id(Rotation), .inout = EcsInOut },
            { .id = ecs_id(ControllerRest), .inout = EcsInOut },
            { .id = UnscaledTime, .oper = EcsOptional, .inout = EcsInOutNone }
        },
        .callback = BoxFirstPersonControllerUpdate
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "ControllerMeshesPrune" }),
        .phase = EcsPostUpdate,
        .run = BoxControllerMeshesPrune
    });
}
