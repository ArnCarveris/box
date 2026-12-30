/**
 * @file render/variants.c
 * @brief The mesh shaders of the scenes: the variants their MeshShaders declare and the variant
 * each shape draws with.
 *
 * A scene compiles one module of the mesh shader per MeshShader it has, preprocessed with the
 * defines of the lighting features of its Scene and of the features of the MeshShader.
 *
 * The code of a feature that is off is not part of the module. MeshShaders with the same
 * defines share a module, across scenes too.
 */

#include "render.h"
#include "variants.h"
#include "packet_material.h"
#include "packet_probe.h"
#include "packet_texture_graph.h"

/** The mesh shaders of a scene */
typedef struct box_variant_scene_t {
    uint32_t lighting;      /**< BOX_RENDER_FEATURE_SCENE features of its Scene */
    uint32_t features;      /**< lighting and the features of every shader */
    uint32_t terrain;       /**< Shader handle of its terrain shader, 0 until a tile needs it */
    uint32_t terrain_features; /**< Features of its terrain shader */
    ecs_vec_t variants;     /**< box_render_variant_t */
    ecs_map_t matches;      /**< Request and blend of a shape to the index of its shader plus
                             *   one, 0 for none */
} box_variant_scene_t;

/** State of the mesh shaders of the scenes */
typedef struct box_variants_t {
    ecs_map_t scenes;       /**< Scene root (0 for the default scene) to box_variant_scene_t */
    ecs_map_t quiet;        /**< Scene roots whose lost features are not logged, to 1 for the
                             *   impostor bakes (box_render_variants_impostor_scene) and 0 for
                             *   the others (box_render_variants_quiet_scene) */
    ecs_query_t *query;     /**< The entities with MeshShader */
    bool dirty;             /**< A MeshShader or a Scene changed since the scenes were built */
} box_variants_t;

/** Singleton that owns the state of the mesh shaders of the scenes */
typedef struct RenderVariants {
    box_variants_t *state; /**< The state */
} RenderVariants;

static ECS_COMPONENT_DECLARE(RenderVariants);

/** Free the shaders of the scenes.
 *
 * @param state The state
 */
static void box_variants_clear(
    box_variants_t *state)
{
    ecs_map_iter_t it = ecs_map_iter(&state->scenes);
    while (ecs_map_next(&it)) {
        box_variant_scene_t *s = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, &s->variants, box_render_variant_t);
        ecs_map_fini(&s->matches);
        ecs_os_free(s);
    }

    ecs_map_clear(&state->scenes);
}

/** Free the state.
 *
 * @param ctx The state
 */
static void box_variants_free(
    void *ctx)
{
    box_variants_t *state = ctx;
    box_variants_clear(state);
    ecs_map_fini(&state->scenes);
    ecs_map_fini(&state->quiet);
    ecs_os_free(state);
}

/** Get the Scene of a scene root, the singleton for the default scene.
 *
 * @param world The world
 * @param scene The scene root, 0 for the default scene
 * @return The Scene, NULL without one
 */
static const Scene* box_variants_scene_get(
    const ecs_world_t *world,
    ecs_entity_t scene)
{
    return scene && ecs_is_alive(world, scene)
        ? ecs_get(world, scene, Scene)
        : ecs_singleton_get(world, Scene);
}

/** Get the BOX_RENDER_FEATURE_SCENE features of a Scene.
 *
 * @param f The Scene, NULL for none
 * @return The features
 */
static uint32_t box_variants_lighting(
    const Scene *f)
{
    uint32_t result = 0;
    if (f) {
        result |= f->baked ? BOX_RENDER_FEATURE_BAKED : 0u;
        result |= f->reflections ? BOX_RENDER_FEATURE_REFLECTIONS : 0u;
        result |= f->punctual_shadows ? BOX_RENDER_FEATURE_PUNCTUAL_SHADOWS : 0u;
        result |= f->cookies ? BOX_RENDER_FEATURE_COOKIES : 0u;
        result |= f->environment ? BOX_RENDER_FEATURE_ENVIRONMENT : 0u;
        result |= f->aerial_perspective ? BOX_RENDER_FEATURE_AERIAL : 0u;
        result |= f->planet_light ? BOX_RENDER_FEATURE_PLANET_LIGHT : 0u;
    }

    return result;
}

uint32_t box_render_variant_features(
    const MeshShader *m)
{
    uint32_t result = 0;
    result |= m->vertex_colors ? BOX_RENDER_FEATURE_VERTEX_COLORS |
        BOX_RENDER_FEATURE_VERTEX_DATA : 0u;
    result |= m->alpha_cutout ? BOX_RENDER_FEATURE_ALPHA_CUTOUT : 0u;
    result |= m->blend != Opaque ? BOX_RENDER_FEATURE_BLEND_MODES : 0u;
    result |= m->transmission ? BOX_RENDER_FEATURE_TRANSMISSION : 0u;
    result |= m->texture_blend ? BOX_RENDER_FEATURE_TEXTURE_BLEND : 0u;
    result |= m->triplanar ? BOX_RENDER_FEATURE_TRIPLANAR : 0u;
    result |= m->sheen ? BOX_RENDER_FEATURE_SHEEN : 0u;
    result |= m->clear_coat ? BOX_RENDER_FEATURE_CLEAR_COAT : 0u;
    result |= m->anisotropy ? BOX_RENDER_FEATURE_ANISOTROPY : 0u;
    result |= m->diffuse_transmission ? BOX_RENDER_FEATURE_DIFFUSE_TRANSMISSION : 0u;
    result |= m->fresnel ? BOX_RENDER_FEATURE_FRESNEL : 0u;
    result |= m->water ? BOX_RENDER_FEATURE_WATER : 0u;
    result |= m->distortion ? BOX_RENDER_FEATURE_DISTORTION : 0u;
    result |= m->texture_scroll ? BOX_RENDER_FEATURE_TEXTURE_SCROLL : 0u;
    result |= m->wind ? BOX_RENDER_FEATURE_WIND : 0u;
    result |= m->texture_layers ? BOX_RENDER_FEATURE_TEXTURE_LAYERS : 0u;
    result |= m->planar_reflection ? BOX_RENDER_FEATURE_PLANAR : 0u;
    result |= m->double_sided ? BOX_RENDER_FEATURE_DOUBLE_SIDED : 0u;
    result |= m->surfaces ? BOX_RENDER_FEATURE_SURFACES : 0u;
    result |= m->vertex_data ? BOX_RENDER_FEATURE_VERTEX_DATA : 0u;
    result |= m->draw_range ? BOX_RENDER_FEATURE_DRAW_RANGE : 0u;
    result |= m->impostors ? BOX_RENDER_FEATURE_IMPOSTORS : 0u;
    result |= m->parallax ? BOX_RENDER_FEATURE_PARALLAX : 0u;

    return result;
}

/** Get the module of a shader: of the mesh shader for the features of a MeshShader and its
 * scene, of its depth prepass, or of the terrain shader.
 *
 * A transmissive shader other than Water ignores TextureLayers, Water every material lobe but
 * its own. The depth module keeps the BOX_RENDER_FEATURE_DEPTH features and has BOX_DEPTH_ONLY.
 *
 * @param world The world
 * @param terrain Whether the module is of the terrain shader
 * @param depth Whether the module is of the depth prepass of a mesh shader
 * @param features The features of the module
 * @return The shader handle, 0 without the box.shader module
 */
static uint32_t box_variants_module(
    const ecs_world_t *world,
    bool terrain,
    bool depth,
    uint32_t features)
{
    ecs_strbuf_t defines = ECS_STRBUF_INIT;
    const uint32_t reads = BOX_RENDER_FEATURE_ALPHA_CUTOUT | BOX_RENDER_FEATURE_WIND |
        BOX_RENDER_FEATURE_IMPOSTORS;
    int32_t i;
    if (!terrain && (features & BOX_RENDER_FEATURE_TRANSMISSIVE) &&
        !(features & BOX_RENDER_FEATURE_WATER))
    {
        features &= ~BOX_RENDER_FEATURE_TEXTURE_LAYERS;
    }

    if (features & BOX_RENDER_FEATURE_WATER) {
        features &= ~(BOX_RENDER_FEATURE_DISTORTION | BOX_RENDER_FEATURE_TRANSMISSION |
            BOX_RENDER_FEATURE_SHEEN | BOX_RENDER_FEATURE_CLEAR_COAT |
            BOX_RENDER_FEATURE_ANISOTROPY | BOX_RENDER_FEATURE_DIFFUSE_TRANSMISSION |
            BOX_RENDER_FEATURE_FRESNEL);
    }

    if (depth) {
        features &= BOX_RENDER_FEATURE_DEPTH;
        features &= features & reads ? ~0u : ~BOX_RENDER_FEATURE_VERTEX_DATA;
        features &= features & BOX_RENDER_FEATURE_ALPHA_CUTOUT
            ? ~0u : ~(BOX_RENDER_FEATURE_TEXTURE_BLEND | BOX_RENDER_FEATURE_TRIPLANAR);
        ecs_strbuf_appendlit(&defines, "BOX_DEPTH_ONLY");
    }

    for (i = 0; i < BOX_RENDER_FEATURE_DEFINES; i ++) {
        const char *define = box_render_feature_define(i);
        if (define && (features & (1u << i))) {
            ecs_strbuf_append(&defines, "%s%s", ecs_strbuf_written(&defines) ? "," : "", define);
        }
    }

    if (terrain) {
        ecs_strbuf_append(&defines, "%sBOX_TERRAIN", ecs_strbuf_written(&defines) ? "," : "");
    }

    if (!depth && (features & BOX_RENDER_FEATURE_TRANSMISSIVE)) {
        ecs_strbuf_append(&defines, "%sBOX_TRANSMISSIVE", ecs_strbuf_written(&defines) ? "," : "");
    }

    char *str = ecs_strbuf_get(&defines);
    uint32_t result = box_shader_variant(world, terrain,
        terrain ? "terrain" : depth ? "mesh_depth" : "mesh", str);
    ecs_os_free(str);

    return result;
}

/** Add a shader to a scene.
 *
 * Of the transmissive shaders only that of a Water keeps alpha_cutout, for the Cutouts of it.
 *
 * @param world The world
 * @param s The scene
 * @param entity The entity with the MeshShader, 0 for the implicit shader
 * @param m The MeshShader
 */
static void box_variants_add(
    const ecs_world_t *world,
    box_variant_scene_t *s,
    ecs_entity_t entity,
    const MeshShader *m)
{
    box_render_variant_t *v = ecs_vec_append_t(NULL, &s->variants, box_render_variant_t);
    const uint32_t state = BOX_RENDER_FEATURE_DOUBLE_SIDED;
    v->entity = entity;
    v->features = box_render_variant_features(m);
    v->blend = (uint8_t)m->blend;
    v->desc = *m;
    if (v->features & BOX_RENDER_FEATURE_IMPOSTORS) {
        v->features = BOX_RENDER_FEATURE_IMPOSTOR_CARDS;
        v->blend = Opaque;
    }

    if (v->features & (BOX_RENDER_FEATURE_TRANSMISSIVE | BOX_RENDER_FEATURE_TEXTURE_BLEND)) {
        v->features &= ~BOX_RENDER_FEATURE_PARALLAX;
    }

    if (v->features & BOX_RENDER_FEATURE_TRANSMISSIVE) {
        v->features &= v->features & BOX_RENDER_FEATURE_WATER ? ~BOX_RENDER_FEATURE_BLEND_MODES :
            ~(BOX_RENDER_FEATURE_BLEND_MODES | BOX_RENDER_FEATURE_ALPHA_CUTOUT);
        v->blend = Opaque;
    }

    v->shader = box_variants_module(world, false, false, s->lighting | (v->features & ~state));
    v->depth = box_variants_module(world, false, true, v->features);
    s->features |= v->features;
}

/** Create the record of a scene, without shaders.
 *
 * @param world The world
 * @param state The state
 * @param scene The scene root, 0 for the default scene
 * @return The scene
 */
static box_variant_scene_t* box_variants_scene_new(
    const ecs_world_t *world,
    box_variants_t *state,
    ecs_entity_t scene)
{
    box_variant_scene_t *result = ecs_os_calloc_t(box_variant_scene_t);
    const Scene *f = box_variants_scene_get(world, scene);
    result->lighting = box_variants_lighting(f);
    const ecs_map_val_t *quiet = ecs_map_get(&state->quiet, scene);
    if (quiet && *quiet) {
        result->lighting |= BOX_RENDER_FEATURE_IMPOSTOR_BAKE;
    }

    result->features = result->lighting;
    result->terrain_features = result->lighting;
    if (f) {
        result->terrain_features |=
            (f->terrain.texture_blend ? BOX_RENDER_FEATURE_TEXTURE_BLEND : 0u) |
            (f->terrain.triplanar ? BOX_RENDER_FEATURE_TRIPLANAR : 0u) |
            (f->terrain.texture_layers ? BOX_RENDER_FEATURE_TEXTURE_LAYERS : 0u) |
            (f->terrain.draw_range ? BOX_RENDER_FEATURE_DRAW_RANGE : 0u);
    }

    ecs_vec_init_t(NULL, &result->variants, box_render_variant_t, 0);
    ecs_map_init(&result->matches, NULL);
    ecs_map_insert_ptr(&state->scenes, scene, result);

    return result;
}

/** Forget the quiet scenes that were deleted.
 *
 * @param world The world
 * @param state The state
 */
static void box_variants_prune(
    const ecs_world_t *world,
    box_variants_t *state)
{
    ecs_vec_t gone;
    int32_t i;
    ecs_map_iter_t it = ecs_map_iter(&state->quiet);
    ecs_vec_init_t(NULL, &gone, ecs_entity_t, 0);
    while (ecs_map_next(&it)) {
        if (!ecs_is_alive(world, ecs_map_key(&it))) {
            *ecs_vec_append_t(NULL, &gone, ecs_entity_t) = ecs_map_key(&it);
        }
    }

    for (i = 0; i < ecs_vec_count(&gone); i ++) {
        ecs_map_remove(&state->quiet, *ecs_vec_get_t(&gone, ecs_entity_t, i));
    }

    ecs_vec_fini_t(NULL, &gone, ecs_entity_t);
}

/** Build the shaders of every scene with a MeshShader again.
 *
 * @param world The world
 * @param state The state
 */
static void box_variants_build(
    const ecs_world_t *world,
    box_variants_t *state)
{
    ecs_iter_t it = ecs_query_iter(world, state->query);
    ecs_vec_t entities, shaders;
    int32_t i;
    ecs_vec_init_t(NULL, &entities, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &shaders, MeshShader, 0);
    box_variants_clear(state);
    box_variants_prune(world, state);
    state->dirty = false;
    while (ecs_query_next(&it)) {
        const MeshShader *m = ecs_field(&it, MeshShader, 0);
        for (i = 0; i < it.count; i ++) {
            *ecs_vec_append_t(NULL, &entities, ecs_entity_t) = it.entities[i];
            *ecs_vec_append_t(NULL, &shaders, MeshShader) = m[i];
        }
    }

    for (i = 0; i < ecs_vec_count(&entities); i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&entities, ecs_entity_t, i);
        ecs_entity_t scene = box_view_scene_of(world, e);
        box_variant_scene_t *s = ecs_map_get_deref(&state->scenes, box_variant_scene_t, scene);
        if (!s) {
            s = box_variants_scene_new(world, state, scene);
        }

        box_variants_add(world, s, e, ecs_vec_get_t(&shaders, MeshShader, i));
    }

    ecs_vec_fini_t(NULL, &entities, ecs_entity_t);
    ecs_vec_fini_t(NULL, &shaders, MeshShader);
}

/** Get the shaders of a scene, built again after a MeshShader or a Scene changed. A scene
 * without a MeshShader has the implicit shader {surfaces: true}.
 *
 * @param world The world
 * @param scene The scene root, 0 for the default scene
 * @return The scene, NULL without the state
 */
static box_variant_scene_t* box_variants_scene(
    const ecs_world_t *world,
    ecs_entity_t scene)
{
    const RenderVariants *variants = ecs_singleton_get(world, RenderVariants);
    box_variants_t *state = variants ? variants->state : NULL;
    box_variant_scene_t *result = NULL;
    if (!state) {
        goto done;
    }

    if (state->dirty) {
        box_variants_build(world, state);
    }

    result = ecs_map_get_deref(&state->scenes, box_variant_scene_t, scene);
    if (!result) {
        result = box_variants_scene_new(world, state, scene);
        box_variants_add(world, result, 0, &(MeshShader){ .surfaces = true });
    }

done:
    return result;
}

uint32_t box_render_scene_features(
    const ecs_world_t *world,
    ecs_entity_t scene)
{
    const box_variant_scene_t *s = box_variants_scene(world, scene);

    return s ? s->features : 0u;
}

uint32_t box_render_terrain_features(
    const ecs_world_t *world,
    ecs_entity_t scene)
{
    const box_variant_scene_t *s = box_variants_scene(world, scene);

    return s ? s->terrain_features : 0u;
}

uint32_t box_render_terrain_shader(
    const ecs_world_t *world,
    ecs_entity_t scene)
{
    box_variant_scene_t *s = box_variants_scene(world, scene);
    uint32_t result = 0;
    if (s && !s->terrain) {
        s->terrain = box_variants_module(world, true, false, s->terrain_features);
    }

    result = s ? s->terrain : 0u;

    return result;
}

void box_render_variants_flush(
    ecs_world_t *world)
{
    bool terrains = ecs_id(Terrain) && ecs_id_in_use(world, ecs_id(Terrain));
    bool cuts = ecs_id(Cutout) && ecs_count_id(world, ecs_id(Cutout));
    ecs_iter_t it = ecs_each(world, Scene);
    ecs_vec_t scenes;
    int32_t i;
    ecs_vec_init_t(NULL, &scenes, ecs_entity_t, 0);
    *ecs_vec_append_t(NULL, &scenes, ecs_entity_t) = 0;
    while (ecs_each_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (it.entities[i] != ecs_id(Scene)) {
                *ecs_vec_append_t(NULL, &scenes, ecs_entity_t) = it.entities[i];
            }
        }
    }

    for (i = 0; i < ecs_vec_count(&scenes); i ++) {
        ecs_entity_t scene = *ecs_vec_get_t(&scenes, ecs_entity_t, i);
        box_variant_scene_t *s = box_variants_scene(world, scene);
        if (cuts && s && ecs_vec_count(&s->variants) == 1 &&
            !ecs_vec_get_t(&s->variants, box_render_variant_t, 0)->entity)
        {
            box_variants_add(world, s, 0, &(MeshShader){ .surfaces = true,
                .alpha_cutout = true });
            ecs_map_clear(&s->matches);
        }

        if (terrains) {
            box_render_terrain_shader(world, scene);
        }
    }

    ecs_vec_fini_t(NULL, &scenes, ecs_entity_t);
    box_shader_variants_flush(world);
}

/** Make the shaders of the scenes at the start of a frame after a MeshShader or a Scene changed,
 * so their modules exist before a view or a capture of the frame draws with them.
 *
 * @param it The iterator of the system
 */
static void BoxVariantsSync(
    ecs_iter_t *it)
{
    box_variants_t *state = it->ctx;
    if (state->dirty) {
        box_render_variants_flush(ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world)));
    }
}

const box_render_variant_t* box_render_variants_of(
    const ecs_world_t *world,
    ecs_entity_t scene,
    int32_t *count)
{
    const box_variant_scene_t *s = box_variants_scene(world, scene);
    *count = s ? ecs_vec_count(&s->variants) : 0;

    return s ? ecs_vec_first(&s->variants) : NULL;
}

/** Count the bits of a set of features.
 *
 * @param bits The features
 * @return Their number
 */
static int32_t box_variants_count(
    uint32_t bits)
{
    int32_t result = 0;
    while (bits) {
        bits &= bits - 1;
        result ++;
    }

    return result;
}

/** Get the features of a shape a shader loses, when the shader can draw the shape.
 *
 * A shader cannot draw a shape without a feature of it that has to match exactly, a blended or
 * transmissive shader cannot draw an opaque shape, a blended shader cannot draw a shape of
 * another blend mode, and a shader without surfaces cannot draw one.
 *
 * @param v The shader
 * @param request BOX_RENDER_FEATURE_MATERIALS features the shape needs
 * @param blend BlendMode of the shape when it is not drawn transmissive
 * @param lost Receives the features of the shape the shader lacks
 * @return Whether the shader can draw the shape
 */
static bool box_variants_usable(
    const box_render_variant_t *v,
    uint32_t request,
    uint8_t blend,
    uint32_t *lost)
{
    bool transmissive = v->features & BOX_RENDER_FEATURE_TRANSMISSIVE;
    bool wanted = request & BOX_RENDER_FEATURE_TRANSMISSIVE;
    bool result = !(v->features & BOX_RENDER_FEATURE_EXACT & ~request) &&
        !(request & BOX_RENDER_FEATURE_IMPOSTORS & ~v->features) &&
        !(request & BOX_RENDER_FEATURE_SURFACES & ~v->features) &&
        !(transmissive && !wanted);
    *lost = request & ~v->features & ~BOX_RENDER_FEATURE_BLEND_MODES;
    if (transmissive) {
        *lost &= v->features & BOX_RENDER_FEATURE_WATER ? ~0u : ~BOX_RENDER_FEATURE_ALPHA_CUTOUT;
    } else if (result && blend != v->blend) {
        result = v->blend == Opaque;
        *lost |= BOX_RENDER_FEATURE_BLEND_MODES;
    }

    return result;
}

/** Append the names of the MeshShader members of a set of features to a string.
 *
 * @param buf The string
 * @param features The features
 * @param blend BlendMode named for BOX_RENDER_FEATURE_BLEND_MODES
 */
static void box_variants_names(
    ecs_strbuf_t *buf,
    uint32_t features,
    uint8_t blend)
{
    static const char *modes[] = { "Opaque", "AlphaBlend", "PremultipliedAlpha", "Additive",
        "Multiply", "Screen", "Subtractive", "Min", "Max" };
    static const struct {
        uint32_t feature;
        const char *name;
    } names[] = {
        { BOX_RENDER_FEATURE_ALPHA_CUTOUT, "alpha_cutout" },
        { BOX_RENDER_FEATURE_BLEND_MODES, "blend: " },
        { BOX_RENDER_FEATURE_TRANSMISSION, "transmission" },
        { BOX_RENDER_FEATURE_TEXTURE_BLEND, "texture_blend" },
        { BOX_RENDER_FEATURE_TRIPLANAR, "triplanar" },
        { BOX_RENDER_FEATURE_SHEEN, "sheen" },
        { BOX_RENDER_FEATURE_CLEAR_COAT, "clear_coat" },
        { BOX_RENDER_FEATURE_ANISOTROPY, "anisotropy" },
        { BOX_RENDER_FEATURE_DIFFUSE_TRANSMISSION, "diffuse_transmission" },
        { BOX_RENDER_FEATURE_FRESNEL, "fresnel" },
        { BOX_RENDER_FEATURE_WATER, "water" },
        { BOX_RENDER_FEATURE_DISTORTION, "distortion" },
        { BOX_RENDER_FEATURE_TEXTURE_SCROLL, "texture_scroll" },
        { BOX_RENDER_FEATURE_WIND, "wind" },
        { BOX_RENDER_FEATURE_TEXTURE_LAYERS, "texture_layers" },
        { BOX_RENDER_FEATURE_PLANAR, "planar_reflection" },
        { BOX_RENDER_FEATURE_DOUBLE_SIDED, "double_sided" },
        { BOX_RENDER_FEATURE_SURFACES, "surfaces" },
        { BOX_RENDER_FEATURE_VERTEX_DATA, "vertex_data" },
        { BOX_RENDER_FEATURE_DRAW_RANGE, "draw_range" },
        { BOX_RENDER_FEATURE_IMPOSTORS, "impostors" },
        { BOX_RENDER_FEATURE_VERTEX_COLORS, "vertex_colors" },
        { BOX_RENDER_FEATURE_PARALLAX, "parallax" }
    };
    int32_t i;
    for (i = 0; i < (int32_t)(sizeof(names) / sizeof(names[0])); i ++) {
        if (features & names[i].feature) {
            bool mode = names[i].feature == BOX_RENDER_FEATURE_BLEND_MODES;
            ecs_strbuf_append(buf, "%s%s%s", ecs_strbuf_written(buf) ? ", " : "", names[i].name,
                mode ? modes[blend <= Max ? blend : Opaque] : "");
        }
    }
}

/** Log the features of a shape no shader of its scene has all of.
 *
 * @param world The world
 * @param scene The scene root, 0 for the default scene
 * @param request The features the shape needs
 * @param blend BlendMode of the shape
 * @param lost The features the shader it draws with lacks, the request when none can draw it
 * @param drawn Whether a shader draws the shape
 */
static void box_variants_report(
    const ecs_world_t *world,
    ecs_entity_t scene,
    uint32_t request,
    uint8_t blend,
    uint32_t lost,
    bool drawn)
{
    const RenderVariants *variants = ecs_singleton_get(world, RenderVariants);
    ecs_strbuf_t needs = ECS_STRBUF_INIT, lacks = ECS_STRBUF_INIT;
    char *path;
    if (ecs_map_get(&variants->state->quiet, scene)) {
        goto done;
    }

    path = scene ? ecs_get_path(world, scene) : NULL;
    if (!(request & BOX_RENDER_FEATURE_TRANSMISSIVE) && blend != Opaque) {
        request |= BOX_RENDER_FEATURE_BLEND_MODES;
    }

    box_variants_names(&needs, request, blend);
    box_variants_names(&lacks, lost, blend);
    char *n = ecs_strbuf_get(&needs), *l = ecs_strbuf_get(&lacks);
    if (drawn) {
        ecs_err("no MeshShader of %s%s has {%s}: its shapes draw without {%s}",
            path ? "scene " : "the default scene", path ? path : "", n ? n : "", l ? l : "");
    } else {
        ecs_err("no MeshShader of %s%s can draw the shapes with {%s}: they are not drawn",
            path ? "scene " : "the default scene", path ? path : "", n ? n : "");
    }

    ecs_os_free(n);
    ecs_os_free(l);
    ecs_os_free(path);
done:
    return;
}

void box_render_variants_impostor_scene(
    ecs_world_t *world,
    ecs_entity_t scene)
{
    const RenderVariants *variants = ecs_singleton_get(world, RenderVariants);
    if (variants && variants->state) {
        ecs_map_ensure(&variants->state->quiet, scene)[0] = 1;
        variants->state->dirty = true;
    }
}

void box_render_variants_quiet_scene(
    ecs_world_t *world,
    ecs_entity_t scene)
{
    const RenderVariants *variants = ecs_singleton_get(world, RenderVariants);
    if (variants && variants->state) {
        ecs_map_ensure(&variants->state->quiet, scene);
        variants->state->dirty = true;
    }
}

const box_render_variant_t* box_render_variant_match(
    const ecs_world_t *world,
    ecs_entity_t scene,
    uint32_t request,
    uint8_t blend)
{
    box_variant_scene_t *s = box_variants_scene(world, scene);
    const box_render_variant_t *result = NULL;
    if (!s) {
        goto done;
    }

    const box_render_variant_t *variants = ecs_vec_first(&s->variants);
    int32_t i, count = ecs_vec_count(&s->variants), best = -1, best_lost = 0, best_extra = 0;
    uint32_t best_bits = 0;
    uint64_t key = ((uint64_t)blend << 32) | request;
    uint64_t *cached = ecs_map_get(&s->matches, key);
    if (cached) {
        result = *cached ? &variants[*cached - 1] : NULL;
        goto done;
    }

    for (i = 0; i < count; i ++) {
        uint32_t lost_bits;
        if (!box_variants_usable(&variants[i], request, blend, &lost_bits)) {
            continue;
        }

        int32_t lost = box_variants_count(lost_bits);
        int32_t extra = box_variants_count(variants[i].features & ~request);
        if (best == -1 || lost < best_lost || (lost == best_lost && extra < best_extra)) {
            best = i;
            best_lost = lost;
            best_extra = extra;
            best_bits = lost_bits;
        }
    }

    if (best == -1 || best_lost) {
        box_variants_report(world, scene, request, blend, best == -1 ? request : best_bits,
            best != -1);
    }

    ecs_map_insert(&s->matches, key, (uint64_t)(best + 1));
    result = best == -1 ? NULL : &variants[best];
done:
    return result;
}

/** Build the shaders of the scenes again after a MeshShader or a Scene changed.
 *
 * @param it The iterator of the observer
 */
static void BoxVariantsOnChange(
    ecs_iter_t *it)
{
    box_variants_t *state = it->ctx;
    state->dirty = true;
}

void box_render_variants_init(
    ecs_world_t *world)
{
    box_variants_t *state = ecs_os_calloc_t(box_variants_t);
    ecs_map_init(&state->scenes, NULL);
    ecs_map_init(&state->quiet, NULL);
    state->dirty = true;
    state->query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "VariantsQuery" }),
        .terms = {{ .id = ecs_id(MeshShader) }},
        .cache_kind = EcsQueryCacheAuto
    });

    ECS_COMPONENT_DEFINE(world, RenderVariants);
    box_state_hooks(world, RenderVariants, box_variants_free);
    ecs_singleton_set(world, RenderVariants, { state });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "variants.Sync" }),
        .phase = EcsOnLoad,
        .run = BoxVariantsSync,
        .ctx = state,
        .immediate = true
    });

    box_state_observer(world, RenderVariants, {
        .entity = ecs_entity(world, { .name = "VariantsOnMeshShader" }),
        .query.terms = {{ .id = ecs_id(MeshShader) }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxVariantsOnChange
    });

    box_state_observer(world, RenderVariants, {
        .entity = ecs_entity(world, { .name = "VariantsOnScene" }),
        .query.terms = {{ .id = ecs_id(Scene) }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxVariantsOnChange
    });
}
