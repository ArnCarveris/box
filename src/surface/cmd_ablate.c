/**
 * @file surface/cmd_ablate.c
 * @brief The ablate command: times the uncapped frames of a view with each of its features off,
 * or at another quality, one at a time, to find what the frames of a scene spend their time on.
 *
 * Every variant waits until the shaders compiled, the loads finished, no pipeline is created
 * and the bakes settled before its frames are timed. A baseline is timed between the sections.
 */

#include "commands.h"
#include "../render/render.h"
#include "../render/stats.h"
#include "../app/stats.h"
#include <math.h>
#include <stdlib.h>

/** Frames a variant is timed over by default */
#define BOX_CMD_ABLATE_FRAMES (120)

/** Frames in a row without a load, a compile or a new pipeline before a variant is timed */
#define BOX_CMD_ABLATE_SETTLE (30)

/** Frames a variant may take to settle before it is timed anyway, marked unsettled */
#define BOX_CMD_ABLATE_TIMEOUT (3000)

/** Frame rate cap of a run, high enough that no frame waits for it */
#define BOX_CMD_ABLATE_UNCAPPED (100000.0f)

/** Options the command takes */
#define BOX_CMD_ABLATE_OPTIONS_MAX (6)

/** Rounds of every step by default, whose median is reported */
#define BOX_CMD_ABLATE_ROUNDS (3)

/** Most rounds of a run */
#define BOX_CMD_ABLATE_ROUNDS_MAX (9)

/** Variants timed at most between two baselines */
#define BOX_CMD_ABLATE_BASELINE_EVERY (4)

/** Fewest frames of the warmup before the first baseline, which lets the GPU clock up */
#define BOX_CMD_ABLATE_WARMUP (300)

/** Smallest difference from the baseline, as a fraction of it, that is not noise */
#define BOX_CMD_ABLATE_NOISE (0.01)

/** Variants listed under the largest costs of the report */
#define BOX_CMD_ABLATE_RANKED (10)

/** Width of the label column of the report */
#define BOX_CMD_ABLATE_LABEL_WIDTH (40)

/** Section of the report a variant is listed under */
typedef enum box_cmd_ablate_section_t {
    BoxCmdAblateResolution = 0,     /**< Resolution scale */
    BoxCmdAblateTextures,           /**< Texture filtering and quality */
    BoxCmdAblateLighting,           /**< Lighting and the features under it */
    BoxCmdAblateEffects,            /**< Effects of the view */
    BoxCmdAblateFeatures            /**< Shader features of the Scene */
} box_cmd_ablate_section_t;

/** A component the ablate command writes */
typedef enum box_cmd_ablate_comp_t {
    BoxCmdAblateCompView,           /**< View of the view */
    BoxCmdAblateCompScene,          /**< Scene of the scene of the camera */
    BoxCmdAblateCompSurface,        /**< Surface of the view */
    BoxCmdAblateCompCount           /**< Number of components */
} box_cmd_ablate_comp_t;

/** Where a run is */
typedef enum box_cmd_ablate_phase_t {
    BoxCmdAblateIdle = 0,  /**< No run started */
    BoxCmdAblateSettle,    /**< Waiting for the step to settle */
    BoxCmdAblateMeasure,   /**< Timing the frames of the step */
    BoxCmdAblateDone,      /**< Finished, the report is ready */
    BoxCmdAblateStopped    /**< Stopped before it finished */
} box_cmd_ablate_phase_t;

/** A variant of a run: the member it changes and how the report lists it */
typedef struct box_cmd_ablate_variant_t {
    char label[48];                 /**< What it changes, such as "shadows off" */
    char note[64];                  /**< What else it changes or what it is, may be empty */
    char path[64];                  /**< Reflected path of the member, such as
                                     *   "lighting.enabled" or "effects[0].enabled" */
    char value[16];                 /**< Value written to the member, as text */
    box_cmd_ablate_section_t section; /**< Section of the report */
    int32_t depth;                  /**< Depth under the variants it depends on */
    box_cmd_ablate_comp_t comp;     /**< Component of the member */
} box_cmd_ablate_variant_t;

/** What a variant changes, to add it to a run */
typedef struct box_cmd_ablate_desc_t {
    box_cmd_ablate_section_t section; /**< Section of the report */
    int32_t depth;                  /**< Depth under the variants it depends on */
    box_cmd_ablate_comp_t comp;     /**< Component of the member */
    const char *path;               /**< Reflected path of the member */
    const char *value;              /**< Value written to the member, as text */
    const char *label;              /**< What it changes */
    const char *note;               /**< What else it changes or what it is, NULL for nothing */
} box_cmd_ablate_desc_t;

/** A step of the schedule of a run: the warmup, a baseline or a round of a variant */
typedef struct box_cmd_ablate_step_t {
    int32_t variant;                /**< Index of the variant, -1 for a baseline or the warmup */
    int32_t baseline;               /**< Index of the baseline, -1 for a variant or the warmup */
    int32_t round;                  /**< Round of the step */
} box_cmd_ablate_step_t;

/** What the frames of a step measured */
typedef struct box_cmd_ablate_measure_t {
    double median_ms;               /**< Median frame interval */
    int32_t frames;                 /**< Frames timed */
    int32_t stalls;                 /**< Frames that waited for a free render packet */
    bool unsettled;                 /**< Timed without settling */
    bool done;                      /**< Timed */
} box_cmd_ablate_measure_t;

/** A round of a variant: the baseline timed before it and what its frames measured */
typedef struct box_cmd_ablate_round_t {
    int32_t before;                 /**< Index of the baseline timed before it */
    box_cmd_ablate_measure_t measure; /**< What its frames measured */
} box_cmd_ablate_round_t;

/** A component the ablate command writes and the values it keeps of it */
typedef struct box_cmd_ablate_component_t {
    ecs_entity_t entity;            /**< The entity, 0 for none */
    ecs_entity_t type;              /**< The component */
    ecs_value_t orig;               /**< The value before the run */
    ecs_value_t base;               /**< The value the steps start from */
    bool touched;                   /**< The run wrote the component */
} box_cmd_ablate_component_t;

/** State of the ablate command */
typedef struct box_cmd_ablate_t {
    ecs_world_t *world;             /**< The world, to free the values with */
    box_cmd_ablate_phase_t phase;   /**< Where the run is */
    box_cmd_ablate_component_t comps[BoxCmdAblateCompCount]; /**< The components it writes */
    ecs_entity_t camera;            /**< Camera of the view */
    float app_fps;                  /**< App.fps before the run */
    bool app_unpaced;               /**< App.unpaced before the run */
    ecs_vec_t variants;             /**< box_cmd_ablate_variant_t, planned once */
    ecs_vec_t steps;                /**< box_cmd_ablate_step_t, the schedule */
    ecs_vec_t results;              /**< box_cmd_ablate_round_t of [variant][round] */
    ecs_vec_t baselines;            /**< box_cmd_ablate_measure_t of every baseline */
    ecs_vec_t samples;              /**< Frame intervals of the step in ms */
    int32_t current;                /**< Step being settled or timed */
    int32_t stable;                 /**< Settled frames in a row */
    int32_t waited;                 /**< Frames since the step was applied */
    bool unsettled;                 /**< The step is timed without settling */
    int32_t pipelines;              /**< Pipelines the GPU created at the last frame */
    int32_t compiles;               /**< Shader modules the GPU compiled at the last frame */
    box_render_bake_progress_t bake; /**< Progress of the bakes */
    int32_t stalls;                 /**< RenderStatus.stalls when the timing began */
    int32_t frames;                 /**< Frames each step is timed over */
    int32_t settle;                 /**< Settled frames in a row before a step is timed */
    int32_t rounds;                 /**< Times every variant is timed */
    double mark;                    /**< Clock at the end of the last frame */
    double started;                 /**< Clock when the run started */
    double elapsed;                 /**< Seconds the run took */
} box_cmd_ablate_t;

/** What the rounds of a variant measured */
typedef struct box_cmd_ablate_result_t {
    const box_cmd_ablate_variant_t *variant; /**< The variant */
    double median_ms;       /**< Median over the rounds of its median frame interval */
    double base_ms;         /**< Median over the rounds of its baseline */
    double delta_ms;        /**< Median over the rounds of its difference from its baseline */
    double noise_ms;        /**< Median over the rounds of its noise */
    int32_t rounds;         /**< Rounds that timed it */
    bool unsettled;         /**< A round timed it without settling */
} box_cmd_ablate_result_t;

/** Names of the sections of the report */
static const char *box_cmd_ablate_sections[] = {
    "Resolution", "Textures", "Lighting", "Effects", "Scene features"
};

/** Scene members the lighting section toggles under the view settings they depend on */
static const char *box_cmd_ablate_lit_members[] = {
    "baked", "reflections", "punctual_shadows", "cookies", "environment",
    "aerial_perspective", "planet_light", NULL
};

/** Get the baseline a round of a variant is compared to, the mean of the baselines before and
 * after it, and the difference from it below which the round is noise: the drift between those
 * baselines, at least BOX_CMD_ABLATE_NOISE of the baseline.
 *
 * @param baselines The baselines
 * @param count Number of baselines
 * @param before Index of the baseline timed before the round
 * @param noise Receives the difference in ms
 * @return The median frame interval of the baseline in ms
 */
static double box_cmd_ablate_base(
    const box_cmd_ablate_measure_t *baselines,
    int32_t count,
    int32_t before,
    double *noise)
{
    const box_cmd_ablate_measure_t *b = &baselines[before];
    const box_cmd_ablate_measure_t *a = before + 1 < count && baselines[before + 1].done ?
        &baselines[before + 1] : NULL;
    double result = a ? (b->median_ms + a->median_ms) / 2 : b->median_ms;
    *noise = fmax(a ? fabs(a->median_ms - b->median_ms) : 0, result * BOX_CMD_ABLATE_NOISE);

    return result;
}

/** Get the name of an entity for the report.
 *
 * @param world The world
 * @param e The entity
 * @return The name, "?" when it is not alive or has none
 */
static const char* box_cmd_ablate_name(
    ecs_world_t *world,
    ecs_entity_t e)
{
    const char *result = e && ecs_is_alive(world, e) ? ecs_get_name(world, e) : NULL;

    return result ? result : "?";
}

/** Get the variant of a step.
 *
 * @param abl The state
 * @param step The step
 * @return The variant, NULL for a baseline or the warmup
 */
static const box_cmd_ablate_variant_t* box_cmd_ablate_variant(
    const box_cmd_ablate_t *abl,
    const box_cmd_ablate_step_t *step)
{
    return step->variant >= 0 ?
        ecs_vec_get_t(&abl->variants, box_cmd_ablate_variant_t, step->variant) : NULL;
}

/** Get where the measurement of a step is stored.
 *
 * @param abl The state
 * @param step The step
 * @return The measurement, NULL for the warmup
 */
static box_cmd_ablate_measure_t* box_cmd_ablate_measure(
    box_cmd_ablate_t *abl,
    const box_cmd_ablate_step_t *step)
{
    box_cmd_ablate_measure_t *result = NULL;
    if (step->variant >= 0) {
        result = &ecs_vec_get_t(&abl->results, box_cmd_ablate_round_t,
            step->variant * abl->rounds + step->round)->measure;
    } else if (step->baseline >= 0) {
        result = ecs_vec_get_t(&abl->baselines, box_cmd_ablate_measure_t, step->baseline);
    }

    return result;
}

/** Point a cursor at a member of a value by its reflected path.
 *
 * @param world The world
 * @param type The type of the value
 * @param ptr The value
 * @param path The path of the member, such as "lighting.enabled" or "effects[0].enabled"
 * @param cur Receives the cursor
 * @return 0 on success, -1 when the type has no such member
 */
static int box_cmd_ablate_member(
    ecs_world_t *world,
    ecs_entity_t type,
    void *ptr,
    const char *path,
    ecs_meta_cursor_t *cur)
{
    *cur = ecs_meta_cursor(world, type, ptr);

    return !cur->valid || ecs_meta_push(cur) || ecs_meta_dotmember(cur, path) ? -1 : 0;
}

/** Free a copy of a component, with its hooks while its type is still registered.
 *
 * @param world The world
 * @param v The copy, its ptr NULL for none
 */
static void box_cmd_ablate_value_free(
    ecs_world_t *world,
    ecs_value_t *v)
{
    if (v->ptr && ecs_is_alive(world, v->type) && ecs_get_type_info(world, v->type)) {
        ecs_value_fini(world, v);
    } else if (v->ptr) {
        ecs_os_free(v->ptr);
    }

    v->ptr = NULL;
}

/** Free the copies of the components of a run, once they are put back.
 *
 * @param world The world
 * @param abl The state
 */
static void box_cmd_ablate_release(
    ecs_world_t *world,
    box_cmd_ablate_t *abl)
{
    int32_t i;
    for (i = 0; i < BoxCmdAblateCompCount; i ++) {
        box_cmd_ablate_value_free(world, &abl->comps[i].orig);
        box_cmd_ablate_value_free(world, &abl->comps[i].base);
    }
}

/** Release the values, the plan and the schedule of a run.
 *
 * @param world The world
 * @param abl The state
 */
static void box_cmd_ablate_clear(
    ecs_world_t *world,
    box_cmd_ablate_t *abl)
{
    int32_t i;
    box_cmd_ablate_release(world, abl);
    for (i = 0; i < BoxCmdAblateCompCount; i ++) {
        abl->comps[i].entity = 0;
        abl->comps[i].touched = false;
    }

    ecs_vec_clear(&abl->variants);
    ecs_vec_clear(&abl->steps);
    ecs_vec_clear(&abl->results);
    ecs_vec_clear(&abl->baselines);
    ecs_vec_clear(&abl->samples);
}

/** Free the state.
 *
 * @param ctx The state
 */
static void box_cmd_ablate_free(
    void *ctx)
{
    box_cmd_ablate_t *abl = ctx;
    box_cmd_ablate_release(abl->world, abl);
    ecs_vec_fini_t(NULL, &abl->variants, box_cmd_ablate_variant_t);
    ecs_vec_fini_t(NULL, &abl->steps, box_cmd_ablate_step_t);
    ecs_vec_fini_t(NULL, &abl->results, box_cmd_ablate_round_t);
    ecs_vec_fini_t(NULL, &abl->baselines, box_cmd_ablate_measure_t);
    ecs_vec_fini_t(NULL, &abl->samples, double);
    ecs_os_free(abl);
}

/** Set a component to the value the steps start from, changed by a variant of its member.
 *
 * @param world The world
 * @param abl The state
 * @param comp The component
 * @param variant The variant, NULL for the value the steps start from
 */
static void box_cmd_ablate_write(
    ecs_world_t *world,
    box_cmd_ablate_t *abl,
    box_cmd_ablate_comp_t comp,
    const box_cmd_ablate_variant_t *variant)
{
    ecs_entity_t e = abl->comps[comp].entity;
    ecs_entity_t type = abl->comps[comp].type;
    const ecs_type_info_t *ti = ecs_get_type_info(world, type);
    ecs_meta_cursor_t cur;
    ecs_value_t value;
    if (!e || !ti || !ecs_is_alive(world, e) || !abl->comps[comp].base.ptr) {
        goto done;
    }

    value = ecs_value_init(world, type, abl->comps[comp].base.ptr);
    if (variant && variant->comp == comp && (box_cmd_ablate_member(world, type, value.ptr,
        variant->path, &cur) || ecs_meta_set_string(&cur, variant->value)))
    {
        ecs_err("ablate: cannot set %s to %s", variant->path, variant->value);
    }

    ecs_set_id(world, e, type, (size_t)ti->size, value.ptr);
    ecs_value_fini(world, &value);
    abl->comps[comp].touched = true;
done:
    return;
}

/** Undo the change of one variant and make the change of the next.
 *
 * @param world The world
 * @param abl The state
 * @param from The variant whose change is in place, NULL for none
 * @param to The variant to change to, NULL for none
 */
static void box_cmd_ablate_apply(
    ecs_world_t *world,
    box_cmd_ablate_t *abl,
    const box_cmd_ablate_variant_t *from,
    const box_cmd_ablate_variant_t *to)
{
    int32_t i;
    for (i = 0; i < BoxCmdAblateCompCount; i ++) {
        if ((from && from->comp == (box_cmd_ablate_comp_t)i) ||
            (to && to->comp == (box_cmd_ablate_comp_t)i))
        {
            box_cmd_ablate_write(world, abl, (box_cmd_ablate_comp_t)i, to);
        }
    }
}

/** Put back the components and the frame rate cap as they were before the run and free the
 * copies of the components.
 *
 * @param world The world
 * @param abl The state
 */
static void box_cmd_ablate_restore(
    ecs_world_t *world,
    box_cmd_ablate_t *abl)
{
    App *app = ecs_singleton_get_mut(world, App);
    int32_t i;
    for (i = 0; i < BoxCmdAblateCompCount; i ++) {
        box_cmd_ablate_component_t *c = &abl->comps[i];
        const ecs_type_info_t *ti = ecs_get_type_info(world, c->type);
        if (c->touched && c->entity && ti && ecs_is_alive(world, c->entity) && c->orig.ptr) {
            ecs_set_id(world, c->entity, c->type, (size_t)ti->size, c->orig.ptr);
        }

        c->touched = false;
    }

    box_cmd_ablate_release(world, abl);
    if (app) {
        app->fps = abl->app_fps;
        app->unpaced = abl->app_unpaced;
        ecs_singleton_modified(world, App);
    }
}

/** Add a variant to the plan of a run.
 *
 * @param abl The state
 * @param desc What it changes
 */
static void box_cmd_ablate_add(
    box_cmd_ablate_t *abl,
    const box_cmd_ablate_desc_t *desc)
{
    box_cmd_ablate_variant_t *v = ecs_vec_append_t(
        NULL, &abl->variants, box_cmd_ablate_variant_t);
    ecs_os_snprintf(v->label, ECS_SIZEOF(v->label), "%s", desc->label);
    ecs_os_snprintf(v->note, ECS_SIZEOF(v->note), "%s", desc->note ? desc->note : "");
    ecs_os_snprintf(v->path, ECS_SIZEOF(v->path), "%s", desc->path);
    ecs_os_snprintf(v->value, ECS_SIZEOF(v->value), "%s", desc->value);
    v->section = desc->section;
    v->depth = desc->depth;
    v->comp = desc->comp;
}

/** Plan the resolution scale and the texture filtering and quality of the surface.
 *
 * @param abl The state
 */
static void box_cmd_ablate_plan_surface(
    box_cmd_ablate_t *abl)
{
    static const Anisotropy anisotropy[] = {
        AnisotropyOff, AnisotropyLow, AnisotropyMedium, AnisotropyHigh, AnisotropyUltra };
    static const char *anisotropy_names[] = { "Off", "Low", "Medium", "High", "Ultra" };
    static const TextureQuality quality[] = {
        TextureQualityLow, TextureQualityMedium, TextureQualityHigh, TextureQualityVeryHigh };
    static const char *quality_names[] = { "Low", "Medium", "High", "VeryHigh" };
    const Surface *s = abl->comps[BoxCmdAblateCompSurface].orig.ptr;
    char label[48];
    int32_t i;
    if (!s) {
        goto done;
    }

    if ((s->resolution_scale > 0 ? s->resolution_scale : 1.0f) < 2) {
        box_cmd_ablate_add(abl, &(box_cmd_ablate_desc_t){
            .section = BoxCmdAblateResolution, .comp = BoxCmdAblateCompSurface,
            .path = "resolution_scale", .value = "2", .label = "resolution_scale 2",
            .note = "a quarter of the pixels" });
    }

    for (i = 0; i < 5; i ++) {
        Anisotropy current = s->anisotropy ? s->anisotropy : AnisotropyMedium;
        if (anisotropy[i] != current) {
            ecs_os_snprintf(label, ECS_SIZEOF(label), "anisotropy %s", anisotropy_names[i]);
            box_cmd_ablate_add(abl, &(box_cmd_ablate_desc_t){
                .section = BoxCmdAblateTextures, .comp = BoxCmdAblateCompSurface,
                .path = "anisotropy", .value = anisotropy_names[i], .label = label });
        }
    }

    for (i = 0; i < 4; i ++) {
        TextureQuality current = s->texture_quality ? s->texture_quality : TextureQualityVeryHigh;
        if (quality[i] != current) {
            ecs_os_snprintf(label, ECS_SIZEOF(label), "texture_quality %s", quality_names[i]);
            box_cmd_ablate_add(abl, &(box_cmd_ablate_desc_t){
                .section = BoxCmdAblateTextures, .comp = BoxCmdAblateCompSurface,
                .path = "texture_quality", .value = quality_names[i], .label = label,
                .note = "loads the textures again" });
        }
    }

done:
    return;
}

/** Test whether any entity has a component.
 *
 * @param world The world
 * @param id The component
 * @return Whether an entity has it
 */
static bool box_cmd_ablate_any(
    ecs_world_t *world,
    ecs_id_t id)
{
    return ecs_count_id(world, id) > 0;
}

/** Test whether the view has an enabled effect with a component.
 *
 * @param world The world
 * @param view The view
 * @param id The component
 * @return Whether an enabled effect of the view has it
 */
static bool box_cmd_ablate_has_effect(
    ecs_world_t *world,
    const View *view,
    ecs_id_t id)
{
    bool result = false;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&view->effects); i ++) {
        const ViewEffect *e = ecs_vec_get_t(&view->effects, ViewEffect, i);
        result = result || (e->enabled && e->effect && ecs_is_alive(world, e->effect) &&
            ecs_has_id(world, e->effect, id));
    }

    return result;
}

/** Plan a lighting member of the View or the Scene turned off.
 *
 * @param abl The state
 * @param comp The component of the member
 * @param depth Depth under the variants it depends on
 * @param path Reflected path of the member
 * @param label What it changes
 * @param note What else it changes or what it is, NULL for nothing
 */
static void box_cmd_ablate_plan_off(
    box_cmd_ablate_t *abl,
    box_cmd_ablate_comp_t comp,
    int32_t depth,
    const char *path,
    const char *label,
    const char *note)
{
    box_cmd_ablate_add(abl, &(box_cmd_ablate_desc_t){
        .section = BoxCmdAblateLighting, .depth = depth, .comp = comp, .path = path,
        .value = "false", .label = label, .note = note });
}

/** Plan the view toggle of a feature the Scene enables and the Scene member under it.
 *
 * @param abl The state
 * @param on The view setting is on and the scene has the feature
 * @param scene_on The Scene member is on
 * @param view_path Path of the view setting in View
 * @param scene_path Path of the member in Scene
 * @param label Label of the view toggle
 * @param scene_label Label of the Scene toggle
 */
static void box_cmd_ablate_plan_pair(
    box_cmd_ablate_t *abl,
    bool on,
    bool scene_on,
    const char *view_path,
    const char *scene_path,
    const char *label,
    const char *scene_label)
{
    if (on) {
        box_cmd_ablate_plan_off(abl, BoxCmdAblateCompView, 1, view_path, label, NULL);
        if (scene_on) {
            box_cmd_ablate_plan_off(abl, BoxCmdAblateCompScene, 2, scene_path, scene_label,
                "shader feature");
        }
    }
}

/** Plan the lighting of the view: lighting as a whole, then under it the shadows, the depth
 * prepass, the baked light, the reflections, the atmosphere, the fog volumes, the environment
 * and the lighting features of the Scene, each only when it is on and the scene has it.
 *
 * @param world The world
 * @param abl The state
 */
static void box_cmd_ablate_plan_lighting(
    ecs_world_t *world,
    box_cmd_ablate_t *abl)
{
    const View *v = abl->comps[BoxCmdAblateCompView].orig.ptr;
    const Scene none = {0};
    const Scene *scene = abl->comps[BoxCmdAblateCompScene].orig.ptr;
    const Scene *s = scene ? scene : &none;
    const LightSettings *l = &v->lighting;
    bool atmosphere = box_cmd_ablate_any(world, ecs_id(Atmosphere)) ||
        box_cmd_ablate_any(world, ecs_id(PlanetAtmosphere));
    bool environment = l->environment.source != 0;
    if (!l->enabled) {
        goto done;
    }

    box_cmd_ablate_plan_off(abl, BoxCmdAblateCompView, 0, "lighting.enabled", "lighting off",
        "and everything under it");
    box_cmd_ablate_plan_pair(abl, v->shadows.enabled, s->punctual_shadows,
        "shadows.enabled", "punctual_shadows", "shadows off", "Scene.punctual_shadows off");
    if (l->depth_prepass) {
        box_cmd_ablate_plan_off(abl, BoxCmdAblateCompView, 1, "lighting.depth_prepass",
            "depth_prepass off",
            box_cmd_ablate_has_effect(world, v, ecs_id(Gtao)) ? "Gtao needs it, off too" : NULL);
    }

    box_cmd_ablate_plan_pair(abl, l->baked && s->baked, true,
        "lighting.baked", "baked", "baked off", "Scene.baked off");
    box_cmd_ablate_plan_pair(abl, l->reflections && s->reflections, true,
        "lighting.reflections", "reflections", "reflections off", "Scene.reflections off");
    box_cmd_ablate_plan_pair(abl, l->atmosphere && atmosphere, s->aerial_perspective,
        "lighting.atmosphere", "aerial_perspective", "atmosphere off",
        "Scene.aerial_perspective off");
    box_cmd_ablate_plan_pair(abl, l->fog_volumes && box_cmd_ablate_any(world, ecs_id(FogVolume)),
        false, "lighting.fog_volumes", NULL, "fog_volumes off", NULL);
    box_cmd_ablate_plan_pair(abl, environment && l->environment.background, false,
        "lighting.environment.background", NULL, "environment.background off", NULL);
    if (environment && s->environment) {
        box_cmd_ablate_plan_off(abl, BoxCmdAblateCompScene, 1, "environment",
            "Scene.environment off", "hemisphere ambient");
    }

    if (s->cookies) {
        box_cmd_ablate_plan_off(abl, BoxCmdAblateCompScene, 1, "cookies", "Scene.cookies off",
            NULL);
    }

    if (s->planet_light) {
        box_cmd_ablate_plan_off(abl, BoxCmdAblateCompScene, 1, "planet_light",
            "Scene.planet_light off", NULL);
    }

done:
    return;
}

/** Get the name of the effect component of an effect entity: its first component of the
 * box.effects module.
 *
 * @param world The world
 * @param effect The effect entity
 * @return The name, NULL when it has none
 */
static const char* box_cmd_ablate_effect_kind(
    ecs_world_t *world,
    ecs_entity_t effect)
{
    ecs_entity_t module = ecs_lookup(world, "box.effects");
    const ecs_type_t *type = ecs_get_type(world, effect);
    const char *result = NULL;
    int32_t i;
    for (i = 0; module && type && i < type->count && !result; i ++) {
        ecs_id_t id = type->array[i];
        if (!ECS_IS_PAIR(id) && ecs_is_alive(world, id) && ecs_get_parent(world, id) == module) {
            result = ecs_get_name(world, id);
        }
    }

    return result;
}

/** Plan the effects of the view: each enabled effect off on its own.
 *
 * @param world The world
 * @param abl The state
 */
static void box_cmd_ablate_plan_effects(
    ecs_world_t *world,
    box_cmd_ablate_t *abl)
{
    const View *v = abl->comps[BoxCmdAblateCompView].orig.ptr;
    char label[48], path[32];
    int32_t i;
    for (i = 0; i < ecs_vec_count(&v->effects); i ++) {
        const ViewEffect *e = ecs_vec_get_t(&v->effects, ViewEffect, i);
        const char *name = e->effect && ecs_is_alive(world, e->effect) ?
            ecs_get_name(world, e->effect) : NULL;
        if (!e->enabled || !e->effect || !ecs_is_alive(world, e->effect)) {
            continue;
        }

        if (name) {
            ecs_os_snprintf(label, ECS_SIZEOF(label), "%s off", name);
        } else {
            ecs_os_snprintf(label, ECS_SIZEOF(label), "effects[%d] off", i);
        }

        ecs_os_snprintf(path, ECS_SIZEOF(path), "effects[%d].enabled", i);
        box_cmd_ablate_add(abl, &(box_cmd_ablate_desc_t){
            .section = BoxCmdAblateEffects, .comp = BoxCmdAblateCompView, .path = path,
            .value = "false", .label = label,
            .note = box_cmd_ablate_effect_kind(world, e->effect) });
    }
}

/** Test whether a Scene member is toggled by the lighting section.
 *
 * @param name The name of the member
 * @return Whether the lighting section toggles it
 */
static bool box_cmd_ablate_lit_member(
    const char *name)
{
    bool result = false;
    int32_t i;
    for (i = 0; box_cmd_ablate_lit_members[i] && !result; i ++) {
        result = !ecs_os_strcmp(name, box_cmd_ablate_lit_members[i]);
    }

    return result;
}

/** Plan the bool members of a struct in the Scene that are on, each toggled off.
 *
 * @param world The world
 * @param abl The state
 * @param type The struct type
 * @param scope Path of the struct in Scene, NULL for Scene itself
 * @param prefix Prefix of the labels
 */
static void box_cmd_ablate_plan_bools(
    ecs_world_t *world,
    box_cmd_ablate_t *abl,
    ecs_entity_t type,
    const char *scope,
    const char *prefix)
{
    void *s = abl->comps[BoxCmdAblateCompScene].orig.ptr;
    const EcsStruct *st = ecs_get(world, type, EcsStruct);
    const ecs_member_t *members = st ? ecs_vec_first_t(&st->members, ecs_member_t) : NULL;
    int32_t i, count = st ? ecs_vec_count(&st->members) : 0;
    ecs_meta_cursor_t cur;
    char label[48], path[64];
    for (i = 0; s && i < count; i ++) {
        const ecs_member_t *m = &members[i];
        if (scope) {
            ecs_os_snprintf(path, ECS_SIZEOF(path), "%s.%s", scope, m->name);
        } else {
            ecs_os_snprintf(path, ECS_SIZEOF(path), "%s", m->name);
        }

        if (m->type != ecs_id(ecs_bool_t) || (!scope && box_cmd_ablate_lit_member(m->name)) ||
            box_cmd_ablate_member(world, ecs_id(Scene), s, path, &cur) || !ecs_meta_get_bool(&cur))
        {
            continue;
        }

        ecs_os_snprintf(label, ECS_SIZEOF(label), "%s.%s off", prefix, m->name);
        box_cmd_ablate_add(abl, &(box_cmd_ablate_desc_t){
            .section = BoxCmdAblateFeatures, .comp = BoxCmdAblateCompScene, .path = path,
            .value = "false", .label = label });
    }
}

/** Append a step to the schedule of a run.
 *
 * @param abl The state
 * @param variant Index of the variant, -1 for a baseline or the warmup
 * @param round Round of the step
 * @param baseline Whether the step is a baseline
 */
static void box_cmd_ablate_step(
    box_cmd_ablate_t *abl,
    int32_t variant,
    int32_t round,
    bool baseline)
{
    box_cmd_ablate_step_t *step = ecs_vec_append_t(NULL, &abl->steps, box_cmd_ablate_step_t);
    step->variant = variant;
    step->round = round;
    step->baseline = -1;
    if (baseline) {
        step->baseline = ecs_vec_count(&abl->baselines);
        ecs_os_memset_t(ecs_vec_append_t(NULL, &abl->baselines, box_cmd_ablate_measure_t), 0,
            box_cmd_ablate_measure_t);
    }
}

/** Schedule the variants of a run: a warmup and a baseline, then every round of the variants,
 * with a baseline after every section and before a variant when BOX_CMD_ABLATE_BASELINE_EVERY
 * variants were timed since the last one.
 *
 * @param abl The state
 */
static void box_cmd_ablate_schedule(
    box_cmd_ablate_t *abl)
{
    const box_cmd_ablate_variant_t *variants = ecs_vec_first_t(
        &abl->variants, box_cmd_ablate_variant_t);
    int32_t count = ecs_vec_count(&abl->variants), r, v, since;
    box_cmd_ablate_round_t *results;
    ecs_vec_set_count_t(NULL, &abl->results, box_cmd_ablate_round_t, count * abl->rounds);
    results = ecs_vec_first_t(&abl->results, box_cmd_ablate_round_t);
    if (results) {
        ecs_os_memset_n(results, 0, box_cmd_ablate_round_t, count * abl->rounds);
    }

    box_cmd_ablate_step(abl, -1, 0, false);
    box_cmd_ablate_step(abl, -1, 0, true);
    for (r = 0; r < abl->rounds; r ++) {
        for (v = 0, since = 0; v < count; v ++) {
            if (since && (since >= BOX_CMD_ABLATE_BASELINE_EVERY ||
                variants[v].section != variants[v - 1].section))
            {
                box_cmd_ablate_step(abl, -1, r, true);
                since = 0;
            }

            results[v * abl->rounds + r].before = ecs_vec_count(&abl->baselines) - 1;
            box_cmd_ablate_step(abl, v, r, false);
            since ++;
        }

        if (since) {
            box_cmd_ablate_step(abl, -1, r, true);
        }
    }
}

/** Plan the variants of a run once, the sections in the order of the report, and schedule them.
 *
 * @param world The world
 * @param abl The state
 */
static void box_cmd_ablate_plan(
    ecs_world_t *world,
    box_cmd_ablate_t *abl)
{
    box_cmd_ablate_plan_surface(abl);
    box_cmd_ablate_plan_lighting(world, abl);
    box_cmd_ablate_plan_effects(world, abl);
    box_cmd_ablate_plan_bools(world, abl, ecs_id(Scene), NULL, "Scene");
    box_cmd_ablate_plan_bools(world, abl, ecs_id(ShaderFeatures), "shader_features.Extended",
        "Extended");
    box_cmd_ablate_plan_bools(world, abl, ecs_id(ShaderFeatures), "shader_features.Terrain",
        "Terrain");
    box_cmd_ablate_schedule(abl);
}

/** Check whether the frame rendered the scene as it settled: no blocking task such as a shader
 * compile or a load, no pipeline created or being created, no shader compiled, no bake.
 *
 * @param world The world
 * @param abl The state
 * @return Whether the frame is settled
 */
static bool box_cmd_ablate_stable(
    ecs_world_t *world,
    box_cmd_ablate_t *abl)
{
    const InProgressTask *tasks = ecs_singleton_get(world, InProgressTask);
    box_render_gpu_stats_t stats;
    bool result = !tasks || !tasks->blocking;
    if (box_render_gpu_stats(world, &stats)) {
        result = result && !stats.pipelines_building && stats.pipelines == abl->pipelines &&
            stats.compiles == abl->compiles;
        abl->pipelines = stats.pipelines;
        abl->compiles = stats.compiles;
    }

    result = box_render_bake_progress(world, &abl->bake) != BoxRenderBakeBusy && result;

    return result;
}

/** Get the frames since the start that waited for a free render packet.
 *
 * @param world The world
 * @return The frames, 0 before the renderer wrote RenderStatus
 */
static int32_t box_cmd_ablate_stalls(
    ecs_world_t *world)
{
    const RenderStatus *r = ecs_singleton_get(world, RenderStatus);

    return r ? r->stalls : 0;
}

/** Get the median of values, which it sorts.
 *
 * @param values The values
 * @param count Number of values
 * @return The median, 0 for no values
 */
static double box_cmd_ablate_median(
    double *values,
    int32_t count)
{
    double result = 0;
    if (count) {
        box_series_sort(values, count);
        result = count % 2 ? values[count / 2] : (values[count / 2 - 1] + values[count / 2]) / 2;
    }

    return result;
}

/** Store what the frames of a step measured.
 *
 * @param world The world
 * @param abl The state
 * @param step The step
 */
static void box_cmd_ablate_store(
    ecs_world_t *world,
    box_cmd_ablate_t *abl,
    const box_cmd_ablate_step_t *step)
{
    box_cmd_ablate_measure_t *m = box_cmd_ablate_measure(abl, step);
    int32_t count = ecs_vec_count(&abl->samples);
    if (m) {
        m->frames = count;
        m->median_ms = box_cmd_ablate_median(ecs_vec_first_t(&abl->samples, double), count);
        m->stalls = box_cmd_ablate_stalls(world) - abl->stalls;
        m->unsettled = abl->unsettled;
        m->done = true;
    }
}

/** Get the frames a step is timed over: those of the run, more for the warmup.
 *
 * @param abl The state
 * @param step The step
 * @return The frames
 */
static int32_t box_cmd_ablate_frames(
    const box_cmd_ablate_t *abl,
    const box_cmd_ablate_step_t *step)
{
    int32_t result = abl->frames;
    if (step->variant < 0 && step->baseline < 0) {
        result = abl->frames * 2 > BOX_CMD_ABLATE_WARMUP ? abl->frames * 2 :
            BOX_CMD_ABLATE_WARMUP;
    }

    return result;
}

/** Finish the step that was timed and apply the next, or end the run after the last.
 *
 * @param world The world
 * @param abl The state
 */
static void box_cmd_ablate_next(
    ecs_world_t *world,
    box_cmd_ablate_t *abl)
{
    const box_cmd_ablate_step_t *steps = ecs_vec_first_t(&abl->steps, box_cmd_ablate_step_t);
    int32_t count = ecs_vec_count(&abl->steps);
    box_cmd_ablate_store(world, abl, &steps[abl->current]);
    abl->current ++;
    if (abl->current >= count) {
        box_cmd_ablate_restore(world, abl);
        abl->phase = BoxCmdAblateDone;
        abl->elapsed = box_app_wall_time() - abl->started;
        ecs_trace("ablate: done after %.0f s, run ablate for the report", abl->elapsed);
    } else {
        box_cmd_ablate_apply(world, abl, box_cmd_ablate_variant(abl, &steps[abl->current - 1]),
            box_cmd_ablate_variant(abl, &steps[abl->current]));
        abl->phase = BoxCmdAblateSettle;
        abl->stable = 0;
        abl->waited = 0;
        abl->bake.stalled = 0;
    }
}

/** Test whether the entities of a run are still alive.
 *
 * @param world The world
 * @param abl The state
 * @return Whether the view and the camera are alive
 */
static bool box_cmd_ablate_alive(
    ecs_world_t *world,
    box_cmd_ablate_t *abl)
{
    ecs_entity_t view = abl->comps[BoxCmdAblateCompView].entity;

    return ecs_is_alive(world, view) && ecs_has(world, view, View) &&
        ecs_is_alive(world, abl->camera);
}

/** Settle and time the step of a run at the end of every frame. A frame of the timing that is
 * not settled starts the settling over, until the step waited BOX_CMD_ABLATE_TIMEOUT frames.
 *
 * @param it The iterator of the system
 */
static void BoxCmdAblate(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_cmd_ablate_t *abl = it->ctx;
    double now = box_app_wall_time();
    double interval = abl->mark > 0 ? (now - abl->mark) * 1000.0 : 0;
    const box_cmd_ablate_step_t *step;
    bool stable;
    abl->mark = now;
    if (abl->phase != BoxCmdAblateSettle && abl->phase != BoxCmdAblateMeasure) {
        goto done;
    }

    if (!box_cmd_ablate_alive(world, abl)) {
        ecs_err("ablate: the view or its camera was deleted, stopped the run");
        box_cmd_ablate_restore(world, abl);
        abl->phase = BoxCmdAblateStopped;
        goto done;
    }

    step = ecs_vec_get_t(&abl->steps, box_cmd_ablate_step_t, abl->current);
    stable = box_cmd_ablate_stable(world, abl);
    abl->waited ++;
    if (abl->phase == BoxCmdAblateSettle) {
        abl->stable = stable ? abl->stable + 1 : 0;
        if (abl->stable >= abl->settle || abl->waited >= BOX_CMD_ABLATE_TIMEOUT) {
            abl->unsettled = abl->stable < abl->settle;
            abl->phase = BoxCmdAblateMeasure;
            abl->stalls = box_cmd_ablate_stalls(world);
            ecs_vec_clear(&abl->samples);
        }
    } else if (!stable && abl->waited < BOX_CMD_ABLATE_TIMEOUT) {
        abl->phase = BoxCmdAblateSettle;
        abl->stable = 0;
    } else {
        ecs_vec_append_t(NULL, &abl->samples, double)[0] = interval;
        if (ecs_vec_count(&abl->samples) >= box_cmd_ablate_frames(abl, step)) {
            box_cmd_ablate_next(world, abl);
        }
    }

done:
    return;
}

/** Find the entity whose Scene holds the features of the scene of a camera: its nearest
 * ancestor with Scene, else the Scene singleton.
 *
 * @param world The world
 * @param camera The camera
 * @return The entity, 0 when the scene has no Scene
 */
static ecs_entity_t box_cmd_ablate_scene(
    ecs_world_t *world,
    ecs_entity_t camera)
{
    ecs_entity_t result = ecs_get_target_for_id(world, camera, EcsChildOf, ecs_id(Scene));
    if (!result && ecs_has(world, ecs_id(Scene), Scene)) {
        result = ecs_id(Scene);
    }

    return result;
}

/** Copy the components of a run before it changes them: the View, the Scene of its camera and
 * the Surface it renders to. The steps start from them with the vsync of the surface off.
 *
 * @param world The world
 * @param abl The state
 * @param view The view
 */
static void box_cmd_ablate_snapshot(
    ecs_world_t *world,
    box_cmd_ablate_t *abl,
    ecs_entity_t view)
{
    int32_t i;
    abl->comps[BoxCmdAblateCompView].entity = view;
    abl->comps[BoxCmdAblateCompScene].entity = box_cmd_ablate_scene(world, abl->camera);
    abl->comps[BoxCmdAblateCompSurface].entity = box_surface_of_view(world, NULL, view);
    abl->comps[BoxCmdAblateCompView].type = ecs_id(View);
    abl->comps[BoxCmdAblateCompScene].type = ecs_id(Scene);
    abl->comps[BoxCmdAblateCompSurface].type = ecs_id(Surface);
    for (i = 0; i < BoxCmdAblateCompCount; i ++) {
        box_cmd_ablate_component_t *c = &abl->comps[i];
        const void *ptr = c->entity ? ecs_get_id(world, c->entity, c->type) : NULL;
        if (!ptr) {
            c->entity = 0;
            continue;
        }

        c->orig = ecs_value_init(world, c->type, ptr);
        c->base = ecs_value_init(world, c->type, ptr);
    }

    if (abl->comps[BoxCmdAblateCompSurface].base.ptr) {
        ((Surface*)abl->comps[BoxCmdAblateCompSurface].base.ptr)->vsync = false;
    }
}

/** Parse the options of the command.
 *
 * @param world The world
 * @param argc Number of options
 * @param argv The options
 * @param abl Receives frames and settle
 * @param view Receives the view of view=, 0 when not given
 * @param stop Receives whether stop was given
 * @return 0 on success, -1 with an error logged
 */
static int box_cmd_ablate_options(
    ecs_world_t *world,
    int32_t argc,
    const ecs_value_t *argv,
    box_cmd_ablate_t *abl,
    ecs_entity_t *view,
    bool *stop)
{
    int result = 0;
    int32_t i;
    abl->frames = BOX_CMD_ABLATE_FRAMES;
    abl->settle = BOX_CMD_ABLATE_SETTLE;
    abl->rounds = BOX_CMD_ABLATE_ROUNDS;
    for (i = 0; i < argc && !result; i ++) {
        const char *arg = box_cmd_arg_str(argc, argv, i);
        box_cmd_option_t r;
        if (!ecs_os_strcmp(arg, "stop")) {
            *stop = true;
        } else if (!ecs_os_strcmp(arg, "start")) {
            continue;
        } else if ((r = box_cmd_option_int(arg, "frames", 1, BOX_COMMAND_FRAMES_MAX,
            &abl->frames)) != BoxCmdOptionOther)
        {
            result = r == BoxCmdOptionInvalid ? -1 : 0;
        } else if ((r = box_cmd_option_int(arg, "settle", 1, BOX_COMMAND_FRAMES_MAX,
            &abl->settle)) != BoxCmdOptionOther)
        {
            result = r == BoxCmdOptionInvalid ? -1 : 0;
        } else if ((r = box_cmd_option_int(arg, "rounds", 1, BOX_CMD_ABLATE_ROUNDS_MAX,
            &abl->rounds)) != BoxCmdOptionOther)
        {
            result = r == BoxCmdOptionInvalid ? -1 : 0;
        } else if (!ecs_os_strncmp(arg, "view=", 5)) {
            view[0] = ecs_lookup_from(world, box_command_scope(world), arg + 5);
            if (!view[0] || !ecs_has(world, view[0], View)) {
                ecs_err("ablate: '%s' is not a view", arg + 5);
                result = -1;
            }
        } else {
            ecs_err("ablate: unknown option '%s', expected start, stop, frames=n, settle=n, "
                "rounds=1..%d or view=path", arg, BOX_CMD_ABLATE_ROUNDS_MAX);
            result = -1;
        }
    }

    return result;
}

/** Start a run on a view: copy its components, uncap the frames and plan the steps.
 *
 * @param world The world
 * @param abl The state
 * @param view The view, 0 for the view of the active camera
 * @return The text, which the caller frees, NULL with an error logged
 */
static char* box_cmd_ablate_start(
    ecs_world_t *world,
    box_cmd_ablate_t *abl,
    ecs_entity_t view)
{
    App *app = ecs_singleton_get_mut(world, App);
    ecs_entity_t camera = view ? ecs_get(world, view, View)->camera :
        box_cmd_render_camera(world, 0, NULL);
    char *result = NULL;
    if (!app) {
        ecs_err("ablate: the world has no box.app.App");
        goto done;
    }

    if (!camera || !ecs_is_alive(world, camera)) {
        ecs_err("ablate: no view with a camera");
        goto done;
    }

    view = view ? view : box_cmd_render_view(world, camera, 0, false);
    if (!view) {
        ecs_err("ablate: no view of the camera");
        goto done;
    }

    box_cmd_ablate_clear(world, abl);
    abl->camera = camera;
    box_cmd_ablate_snapshot(world, abl, view);
    box_cmd_ablate_plan(world, abl);
    abl->app_fps = app->fps;
    abl->app_unpaced = app->unpaced;
    app->fps = BOX_CMD_ABLATE_UNCAPPED;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    if (abl->comps[BoxCmdAblateCompSurface].entity) {
        box_cmd_ablate_write(world, abl, BoxCmdAblateCompSurface, NULL);
    }

    abl->phase = BoxCmdAblateSettle;
    abl->current = 0;
    abl->stable = 0;
    abl->waited = 0;
    abl->bake = (box_render_bake_progress_t){0};
    abl->started = box_app_wall_time();
    result = flecs_asprintf("ablate: started on %s, %d variants in %d rounds, %d steps of %d "
        "frames; run ablate for the progress and the report, ablate stop to stop\n",
        box_cmd_ablate_name(world, view), ecs_vec_count(&abl->variants), abl->rounds,
        ecs_vec_count(&abl->steps), abl->frames);
done:
    return result;
}

/** Describe the progress of a run.
 *
 * @param world The world
 * @param abl The state
 * @return The text, which the caller frees
 */
static char* box_cmd_ablate_progress(
    ecs_world_t *world,
    const box_cmd_ablate_t *abl)
{
    const box_cmd_ablate_step_t *step = ecs_vec_get_t(
        &abl->steps, box_cmd_ablate_step_t, abl->current);
    const box_cmd_ablate_variant_t *variant = box_cmd_ablate_variant(abl, step);
    const InProgressTask *tasks = ecs_singleton_get(world, InProgressTask);
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    ecs_strbuf_append(&buf, "ablate: step %d of %d, round %d of %d, %s: ", abl->current + 1,
        ecs_vec_count(&abl->steps), step->round + 1, abl->rounds,
        variant ? variant->label : step->baseline >= 0 ? "baseline" : "warmup");
    if (abl->phase == BoxCmdAblateMeasure) {
        ecs_strbuf_append(&buf, "timing frame %d of %d", ecs_vec_count(&abl->samples),
            box_cmd_ablate_frames(abl, step));
    } else {
        ecs_strbuf_append(&buf, "settling, %d of %d frames settled, waited %d",
            abl->stable, abl->settle, abl->waited);
        if (tasks && tasks->count && tasks->tasks[0].name) {
            ecs_strbuf_append(&buf, " (%s)", tasks->tasks[0].name);
        }
    }

    ecs_strbuf_append(&buf, ", %.0f s\n", box_app_wall_time() - abl->started);

    return ecs_strbuf_get(&buf);
}

/** Combine the rounds of every variant of a run.
 *
 * @param abl The state
 * @return One result per variant, which the caller frees
 */
static box_cmd_ablate_result_t* box_cmd_ablate_results(
    const box_cmd_ablate_t *abl)
{
    const box_cmd_ablate_round_t *rounds = ecs_vec_first_t(
        &abl->results, box_cmd_ablate_round_t);
    const box_cmd_ablate_measure_t *baselines = ecs_vec_first_t(
        &abl->baselines, box_cmd_ablate_measure_t);
    int32_t r, v, count = ecs_vec_count(&abl->variants);
    box_cmd_ablate_result_t *result = ecs_os_calloc_n(box_cmd_ablate_result_t,
        count ? count : 1);
    double m[BOX_CMD_ABLATE_ROUNDS_MAX], b[BOX_CMD_ABLATE_ROUNDS_MAX];
    double d[BOX_CMD_ABLATE_ROUNDS_MAX], n[BOX_CMD_ABLATE_ROUNDS_MAX];
    for (v = 0; v < count; v ++) {
        box_cmd_ablate_result_t *res = &result[v];
        res->variant = ecs_vec_get_t(&abl->variants, box_cmd_ablate_variant_t, v);
        for (r = 0; r < abl->rounds; r ++) {
            const box_cmd_ablate_round_t *round = &rounds[v * abl->rounds + r];
            int32_t k = res->rounds;
            if (!round->measure.done) {
                continue;
            }

            b[k] = box_cmd_ablate_base(baselines, ecs_vec_count(&abl->baselines),
                round->before, &n[k]);
            m[k] = round->measure.median_ms;
            d[k] = m[k] - b[k];
            res->unsettled = res->unsettled || round->measure.unsettled;
            res->rounds ++;
        }

        res->median_ms = box_cmd_ablate_median(m, res->rounds);
        res->base_ms = box_cmd_ablate_median(b, res->rounds);
        res->delta_ms = box_cmd_ablate_median(d, res->rounds);
        res->noise_ms = box_cmd_ablate_median(n, res->rounds);
    }

    return result;
}

/** Append the header of the report: the view, the surface, the baselines and their drift.
 *
 * @param world The world
 * @param abl The state
 * @param buf The output
 */
static void box_cmd_ablate_header(
    ecs_world_t *world,
    const box_cmd_ablate_t *abl,
    ecs_strbuf_t *buf)
{
    const box_cmd_ablate_measure_t *baselines = ecs_vec_first_t(
        &abl->baselines, box_cmd_ablate_measure_t);
    const SurfaceStatus *ss = abl->comps[BoxCmdAblateCompSurface].entity ?
        ecs_get(world, abl->comps[BoxCmdAblateCompSurface].entity, SurfaceStatus) : NULL;
    double lo = 0, hi = 0, sum = 0, drift;
    int32_t i, count = ecs_vec_count(&abl->baselines), timed = 0, stalls = 0, frames = 0;
    for (i = 0; i < count; i ++) {
        if (baselines[i].done) {
            lo = timed ? fmin(lo, baselines[i].median_ms) : baselines[i].median_ms;
            hi = timed ? fmax(hi, baselines[i].median_ms) : baselines[i].median_ms;
            sum += baselines[i].median_ms;
            stalls += baselines[i].stalls;
            frames += baselines[i].frames;
            timed ++;
        }
    }

    sum = timed ? sum / timed : 0;
    drift = hi - lo;
    ecs_strbuf_append(buf, "ablate %s (camera %s)",
        box_cmd_ablate_name(world, abl->comps[BoxCmdAblateCompView].entity),
        box_cmd_ablate_name(world, abl->camera));
    if (ss) {
        ecs_strbuf_append(buf, ", %dx%d rendered at %dx%d", ss->width, ss->height,
            ss->render_width, ss->render_height);
    }

    ecs_strbuf_append(buf, ", %d rounds of %d frames per step, uncapped without vsync, %.0f s\n",
        abl->rounds, abl->frames, abl->elapsed);
    ecs_strbuf_append(buf, "baseline %.2f ms (%.1f fps), mean of %d baselines from %.2f to "
        "%.2f ms (%.1f%%)", sum, sum > 0 ? 1000.0 / sum : 0.0, timed, lo, hi,
        sum > 0 ? 100.0 * drift / sum : 0.0);
    if (frames) {
        ecs_strbuf_append(buf, "; %.0f%% of their frames waited for the renderer (GPU bound)",
            100.0 * stalls / frames);
    }

    ecs_strbuf_append(buf, "\ndelta: the median over the rounds of the step minus the baselines "
        "around it, negative is faster, the time the feature costs; ~noise when within the "
        "drift of those baselines or %.0f%%\n", BOX_CMD_ABLATE_NOISE * 100);
}

/** Append the line of a variant.
 *
 * @param buf The output
 * @param r The rounds of the variant
 */
static void box_cmd_ablate_line(
    ecs_strbuf_t *buf,
    const box_cmd_ablate_result_t *r)
{
    int32_t indent = 2 + r->variant->depth * 2;
    int32_t width = BOX_CMD_ABLATE_LABEL_WIDTH - indent;
    ecs_strbuf_append(buf, "%*s%-*s", indent, "", width, r->variant->label);
    if (!r->rounds) {
        ecs_strbuf_appendstr(buf, "   not timed\n");
        goto done;
    }

    ecs_strbuf_append(buf, "%7.2f ms %+7.2f ms %+6.1f%%", r->median_ms, r->delta_ms,
        r->base_ms > 0 ? 100.0 * r->delta_ms / r->base_ms : 0.0);
    if (fabs(r->delta_ms) <= r->noise_ms) {
        ecs_strbuf_appendstr(buf, "  ~noise");
    }

    if (r->unsettled) {
        ecs_strbuf_appendstr(buf, "  unsettled");
    }

    if (r->variant->note[0]) {
        ecs_strbuf_append(buf, "  (%s)", r->variant->note);
    }

    ecs_strbuf_appendch(buf, '\n');
done:
    return;
}

/** Append the variants that save the most time beyond their noise, most first.
 *
 * @param buf The output
 * @param results The rounds of every variant
 * @param count Number of variants
 */
static void box_cmd_ablate_rank(
    ecs_strbuf_t *buf,
    const box_cmd_ablate_result_t *results,
    int32_t count)
{
    double last = -INFINITY;
    int32_t n, i;
    ecs_strbuf_appendstr(buf, "\nLargest costs\n");
    for (n = 0; n < BOX_CMD_ABLATE_RANKED; n ++) {
        const box_cmd_ablate_result_t *best = NULL;
        for (i = 0; i < count; i ++) {
            const box_cmd_ablate_result_t *r = &results[i];
            if (r->rounds && r->delta_ms < -r->noise_ms && r->delta_ms > last &&
                (!best || r->delta_ms < best->delta_ms))
            {
                best = r;
            }
        }

        if (!best) {
            break;
        }

        last = best->delta_ms;
        ecs_strbuf_append(buf, "  %2d. %-*s %6.2f ms  %s\n", n + 1,
            BOX_CMD_ABLATE_LABEL_WIDTH - 6, best->variant->label, -best->delta_ms,
            box_cmd_ablate_sections[best->variant->section]);
    }

    if (!n) {
        ecs_strbuf_appendstr(buf, "  no step is faster beyond the noise\n");
    }
}

/** Write the report of a finished or stopped run.
 *
 * @param world The world
 * @param abl The state
 * @return The text, which the caller frees
 */
static char* box_cmd_ablate_report(
    ecs_world_t *world,
    const box_cmd_ablate_t *abl)
{
    box_cmd_ablate_result_t *results = box_cmd_ablate_results(abl);
    int32_t i, count = ecs_vec_count(&abl->variants), section = -1;
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    box_cmd_ablate_header(world, abl, &buf);
    if (abl->phase == BoxCmdAblateStopped) {
        ecs_strbuf_append(&buf, "stopped after %d of %d steps\n", abl->current,
            ecs_vec_count(&abl->steps));
    }

    for (i = 0; i < count; i ++) {
        if (results[i].variant->section != section) {
            section = results[i].variant->section;
            ecs_strbuf_append(&buf, "\n%-*s    median     delta\n", BOX_CMD_ABLATE_LABEL_WIDTH,
                box_cmd_ablate_sections[section]);
        }

        box_cmd_ablate_line(&buf, &results[i]);
    }

    box_cmd_ablate_rank(&buf, results, count);
    ecs_os_free(results);

    return ecs_strbuf_get(&buf);
}

/** The ablate command: start a run, stop it, print its progress or its report.
 *
 * @param ctx The call context
 * @param argc Number of options
 * @param argv The options
 * @param result Receives the output
 */
static void box_cmd_ablate(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    box_cmd_ablate_t *abl = ctx->ctx;
    box_cmd_ablate_t opts = {0};
    ecs_entity_t view = 0;
    bool stop = false;
    bool running;
    if (box_cmd_ablate_options(world, argc, argv, &opts, &view, &stop)) {
        goto done;
    }

    running = abl->phase == BoxCmdAblateSettle || abl->phase == BoxCmdAblateMeasure;
    if (stop) {
        if (running) {
            box_cmd_ablate_restore(world, abl);
            abl->phase = BoxCmdAblateStopped;
            abl->elapsed = box_app_wall_time() - abl->started;
        }

        *(char**)result->ptr = ecs_os_strdup(running ? "ablate: stopped\n" : "ablate: idle\n");
    } else if (argc || abl->phase == BoxCmdAblateIdle) {
        if (running) {
            box_cmd_ablate_restore(world, abl);
        }

        abl->frames = opts.frames;
        abl->settle = opts.settle;
        abl->rounds = opts.rounds;
        *(char**)result->ptr = box_cmd_ablate_start(world, abl, view);
    } else if (running) {
        *(char**)result->ptr = box_cmd_ablate_progress(world, abl);
    } else {
        *(char**)result->ptr = box_cmd_ablate_report(world, abl);
    }

done:
    return;
}

void box_cmd_ablate_init(
    ecs_world_t *world)
{
    box_cmd_ablate_t *abl = ecs_os_calloc_t(box_cmd_ablate_t);
    ecs_function_desc_t desc = {
        .name = "ablate",
        .return_type = ecs_id(ecs_string_t),
        .callback = box_cmd_ablate,
        .ctx = abl
    };
    abl->world = world;
    ecs_vec_init_t(NULL, &abl->variants, box_cmd_ablate_variant_t, 0);
    ecs_vec_init_t(NULL, &abl->steps, box_cmd_ablate_step_t, 0);
    ecs_vec_init_t(NULL, &abl->results, box_cmd_ablate_round_t, 0);
    ecs_vec_init_t(NULL, &abl->baselines, box_cmd_ablate_measure_t, 0);
    ecs_vec_init_t(NULL, &abl->samples, double, 0);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Ablate" }),
        .phase = EcsPostFrame,
        .run = BoxCmdAblate,
        .ctx = abl,
        .ctx_free = box_cmd_ablate_free,
        .immediate = true
    });

    box_cmd_options_register(&desc, 0, BOX_CMD_ABLATE_OPTIONS_MAX,
        "start (default when idle), stop, frames=n timed per step (default 120), "
        "settle=n settled frames before timing (default 30), rounds=n of every step "
        "(default 3), view=path (default: the view of the active camera)");

    box_command_register(world,
        "Find what a scene spends its frames on: time the uncapped frames of the view with each "
        "feature off or at another quality, one at a time; run again for the progress and the "
        "report", desc);
}
