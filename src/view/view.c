/**
 * @file view/view.c
 * @brief Registers the components of the box.view module and the scene membership query.
 *
 * An entity belongs to itself when it has Scene, else to its nearest ancestor with Scene, else
 * to the default scene. The query caches the source of the Scene term per table, so finding
 * the scene of an entity is a table lookup, never a walk up the hierarchy.
 */

#define BOX_VIEW_IMPL
#include <box.h>

ECS_TAG_DECLARE(HistoryReset);

/** Singleton that holds the scene membership query of a world */
typedef struct ViewScenes {
    ecs_query_t *query; /**< Entities with Scene on themselves or an ancestor */
} ViewScenes;

/** Component id of ViewScenes */
static ECS_COMPONENT_DECLARE(ViewScenes);

ecs_entity_t box_view_scene_of(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t result = 0;
    ecs_iter_t it;
    const ViewScenes *scenes = ecs_singleton_get(world, ViewScenes);
    if (!scenes || !scenes->query || !e) {
        goto done;
    }

    if (ecs_query_has(scenes->query, e, &it)) {
        result = ecs_field_is_self(&it, 0) ? e : ecs_field_src(&it, 0);
        ecs_iter_fini(&it);
    }

done:
    return result;
}

ecs_entity_t box_view_scene_field(
    const ecs_iter_t *it,
    int8_t field,
    int32_t row)
{
    ecs_entity_t result = 0;
    if (!ecs_field_is_set(it, field)) {
        goto done;
    }

    result = ecs_field_is_self(it, field) ? it->entities[row] : ecs_field_src(it, field);
done:
    return result;
}

/** Register the cached query that knows the scene of every entity in a scene.
 *
 * @param world The world
 */
static void box_view_scenes_init(
    ecs_world_t *world)
{
    ecs_set_name_prefix(world, "View");
    ECS_COMPONENT_DEFINE(world, ViewScenes);
    ecs_set_name_prefix(world, NULL);
    ecs_set_hooks(world, ViewScenes, { .ctor = flecs_default_ctor });
    ecs_query_t *q = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "SceneMembers" }),
        .terms = {{
            .id = ecs_id(Scene),
            .src.id = EcsSelf | EcsUp,
            .trav = EcsChildOf,
            .inout = EcsInOutNone
        }},
        .cache_kind = EcsQueryCacheAuto,
        .flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled
    });
    ecs_singleton_set(world, ViewScenes, { .query = q });
}

/** Construct View values that are lit, sample the baked lighting and the reflection probes of
 * their scene, render its atmosphere and fog volumes, light with an environment at intensity 1,
 * have the documented shadow and grid defaults and cull with occlusion down to one pixel.
 *
 * The shadow lookup moves along the geometric normal by 2 texels times 1 - N.L: Esoterica's
 * offset scale, and the smallest offset that keeps a normal mapped floor under a 10 degree sun
 * free of acne.
 *
 * It compares 2 texels closer to the light, which covers the depth slope across the 3 texel
 * tent where the light is too steep for the offset to help (N.L above 0.5). A 0.1 band at the
 * edge of a cascade blends into the next one.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_view_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    View *values = ptr;
    int32_t i;
    ecs_os_memset(ptr, 0, ti->size * count);
    for (i = 0; i < count; i ++) {
        values[i].lighting.enabled = true;
        values[i].lighting.baked = true;
        values[i].lighting.reflections = true;
        values[i].lighting.depth_prepass = true;
        values[i].lighting.atmosphere = true;
        values[i].lighting.fog_volumes = true;
        values[i].lighting.fog_distance = 100.0f;
        values[i].lighting.environment.intensity = 1.0f;
        values[i].shadows = (ShadowSettings){
            .cascades = 4,
            .resolution = 2048,
            .max_distance = 200.0f,
            .split_lambda = 0.7f,
            .depth_bias = 2.0f,
            .normal_offset = 2.0f,
            .filter_size = 3,
            .fade = 0.2f,
            .blend = 0.1f,
            .interval = {1, 1, 1, 1}
        };
        values[i].culling = (CullSettings){
            .enabled = true,
            .occlusion = true,
            .min_dimension_px = 1.0f,
            .bounds = true,
            .portals = true
        };
        values[i].debug.grid = (GridSettings){
            .cell_size = 1.0f,
            .major_every = 10,
            .fade_distance = 100.0f,
            .line_width = 1.0f,
            .color = {128, 128, 128, 128},
            .major_color = {128, 128, 128, 200}
        };
        values[i].debug.wireframe_color = (rgba){255, 255, 255, 200};
        values[i].debug.wireframe_width = 1.0f;
        values[i].debug.bvh.leaves = true;
    }
}

int box_view_compare(
    int32_t order_a,
    ecs_entity_t a,
    int32_t order_b,
    ecs_entity_t b)
{
    int result = (order_a > order_b) - (order_a < order_b);
    if (!result) {
        result = (a > b) - (a < b);
    }

    return result;
}

/** Get the world transform of a follower of a layer from its source.
 *
 * @param source World transform of the source
 * @param scale Units of the source's world per unit of the follower's, above 0
 * @param camera Whether the follower is a camera, which keeps the basis of the source
 * @param out Receives the world transform of the follower
 */
static void box_view_layer_place(
    const WorldTransform *source,
    double scale,
    bool camera,
    WorldTransform *out)
{
    int32_t i;
    float shrink = camera ? 1.0f : (float)(1.0 / scale);

    for (i = 0; i < 3; i ++) {
        out->position[i] = source->position[i] / scale;
        glm_vec3_scale(ECS_CONST_CAST(float*, source->basis[i]), shrink, out->basis[i]);
    }
}

/** Place the followers of layers from their sources (LayerFollow), after the world transforms
 * of the frame. A follower with a Camera also takes the fov and aspect ratio of the camera of its
 * source. Values are written only when they change.
 *
 * @param it The system iterator
 */
static void BoxViewLayers(
    ecs_iter_t *it)
{
    const LayerFollow *follow = ecs_field(it, LayerFollow, 0);
    int32_t i;

    for (i = 0; i < it->count; i ++) {
        ecs_world_t *world = it->world;
        ecs_entity_t e = it->entities[i];
        ecs_entity_t source = follow[i].source;
        WorldTransform buf, placed = {0};

        if (!source || !ecs_is_alive(world, source) || follow[i].scale <= 0) {
            continue;
        }

        const WorldTransform *from = box_transform_world(world, source, &buf);
        if (!from) {
            continue;
        }

        const Camera *camera = ecs_get(world, e, Camera);
        box_view_layer_place(from, follow[i].scale, camera != NULL, &placed);

        const WorldTransform *was = ecs_get(world, e, WorldTransform);
        if (!was || memcmp(was, &placed, sizeof(WorldTransform))) {
            ecs_set_ptr(world, e, WorldTransform, &placed);
        }

        const Camera *lens = camera ? ecs_get(world, source, Camera) : NULL;
        if (lens && (lens->fov != camera->fov || lens->aspect_ratio != camera->aspect_ratio)) {
            Camera settings = *camera;
            settings.fov = lens->fov;
            settings.aspect_ratio = lens->aspect_ratio;
            ecs_set_ptr(world, e, Camera, &settings);
        }
    }
}

/** Register LayerFollow and the system that places the followers. BoxTransform is imported
 * first, so this PreStore system runs after the world transforms of the frame.
 *
 * @param world The world
 */
static void box_view_layers_init(
    ecs_world_t *world)
{
    ECS_META_COMPONENT(world, LayerFollow);
    ecs_add_pair(world, ecs_id(LayerFollow), EcsWith, ManualTransform);
    ecs_add_pair(world, ecs_id(LayerFollow), EcsWith, DynamicTransform);
    ecs_add_pair(world, ecs_id(LayerFollow), EcsWith, ecs_id(WorldTransform));

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Layers" }),
        .phase = EcsPreStore,
        .query.terms = {{ .id = ecs_id(LayerFollow), .inout = EcsIn }},
        .callback = BoxViewLayers
    });
}

void BoxViewImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxView);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxCamera);

    ECS_META_COMPONENT(world, ClearSettings);
    ECS_META_COMPONENT(world, EnvironmentSettings);
    ECS_META_COMPONENT(world, LightSettings);
    ECS_META_COMPONENT(world, ShadowSettings);
    ECS_META_COMPONENT(world, CullSettings);
    ECS_META_COMPONENT(world, GridSettings);
    ECS_META_COMPONENT(world, WireframeMode);
    ECS_META_COMPONENT(world, OverdrawMode);
    ECS_META_COMPONENT(world, BvhDebug);
    ECS_META_COMPONENT(world, PortalDebug);
    ecs_set_name_prefix(world, "View");
    ECS_META_COMPONENT(world, ViewDebug);
    ecs_set_name_prefix(world, NULL);
    ECS_META_COMPONENT(world, LodSettings);
    ecs_set_name_prefix(world, "View");
    ECS_META_COMPONENT(world, ViewEffect);
    ecs_set_name_prefix(world, NULL);
    box_types_default(world, ViewEffect, { .enabled = true });
    ECS_META_COMPONENT(world, View);
    box_owned_hooks(world, View, BOX_OWNED_VEC(View, effects, ViewEffect));
    ecs_set_hooks(world, View, { .ctor = box_view_ctor });
    ECS_META_COMPONENT(world, TerrainShaderFeatures);
    ECS_META_COMPONENT(world, Scene);
    ECS_TAG_DEFINE(world, HistoryReset);
    ECS_META_COMPONENT(world, ViewFreeze);
    ecs_set_hooks(world, ViewFreeze, { .ctor = flecs_default_ctor });
    ecs_set_name_prefix(world, "View");
    ECS_META_COMPONENT(world, ViewOutline);
    ecs_set_name_prefix(world, NULL);
    box_owned_hooks(world, ViewOutline, BOX_OWNED_VEC(ViewOutline, entities, ecs_entity_t));
    box_types_default(world, ViewOutline, {
        .color = {230, 128, 32, 255},
        .active_color = {255, 186, 76, 255},
        .width = 2.0f,
        .hidden = 0.35f
    });
    box_view_scenes_init(world);
    box_view_layers_init(world);
}
