/**
 * @file asset/preview.c
 * @brief Previews: an image of a template or prefab of a script file on its own, rendered in a
 * scene that no view of the world sees and kept as a PNG named by a hash of its source.
 *
 * A declaration the world loaded from the file is instantiated in the world, another one in a
 * world of the previews that never runs, after the files a scene that includes the file loads
 * before it. The work runs within a budget of each frame, the previews entities show first.
 */

#include "asset.h"
#include "../render/captures.h"
#include "../render/variants.h"
#include "../surface/commands.h"
#include "../texture/texture.h"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "../posix.h"

/** Version of the images, part of their hash: a change of the rig, the framing or what a
 * preview loads makes the images of an older version unused */
#define BOX_ASSET_PREVIEW_VERSION "box.asset.preview 3"

/** Name of the JobGroup of the previews, whose units are the previews being made */
#define BOX_ASSET_PREVIEW_TASK "Rendering previews"

/** Renders in flight at once */
#define BOX_ASSET_PREVIEW_JOBS (4)

/** Seconds of a frame the previews spend on the work of queued previews, after which they
 * start no more work in the frame */
#define BOX_ASSET_PREVIEW_BUDGET (0.004)

/** Entities whose components a copy into the scene of a render copies in a frame */
#define BOX_ASSET_PREVIEW_COPY (32)

/** Most entities an instance has for its preview to be rendered */
#define BOX_ASSET_PREVIEW_ENTITIES (4096)

/** Frames a copy waits before its bounds are read: its shapes resolve and enter the spatial
 * index in the frames after it is made */
#define BOX_ASSET_PREVIEW_SETTLE (2)

/** Frames a copy waits at most for the textures it samples and the meshes of its shapes */
#define BOX_ASSET_PREVIEW_TEXTURE_WAIT (120)

/** Frames a capture waits at most for its file */
#define BOX_ASSET_PREVIEW_WRITE_WAIT (600)

/** Frames the world of the previews is kept without a preview that uses it */
#define BOX_ASSET_PREVIEW_IDLE (1800)

/** Vertical field of view in degrees of the camera of a preview */
#define BOX_ASSET_PREVIEW_FOV (35.0f)

/** Smallest radius a preview is framed with, in world units */
#define BOX_ASSET_PREVIEW_RADIUS (0.25f)

/** Space around the copy as a multiple of the size it takes in the image */
#define BOX_ASSET_PREVIEW_MARGIN (1.05f)

/** Stage of the render of a preview */
typedef enum box_asset_stage_t {
    BoxAssetCopy,       /**< The components of the instance are copied into the scene */
    BoxAssetSettle,     /**< The copy waits for its shapes and textures */
    BoxAssetCaptured,   /**< The capture was requested, its file is awaited */
} box_asset_stage_t;

/** What the work of a queued preview did */
typedef enum box_asset_step_t {
    BoxAssetDone,       /**< It needs nothing more from the queue */
    BoxAssetMore,       /**< A step of its work was done, more follow */
    BoxAssetWait,       /**< It waits for a render to finish */
} box_asset_step_t;

/** What a preview entity shows and what it waits for */
typedef struct box_asset_record_t {
    ecs_entity_t entity;    /**< The preview entity */
    uint64_t id;            /**< Hash of the file and path box.asset.preview made it for */
    uint64_t key;           /**< Hash of the source of the image it shows or awaits */
    uint64_t file;          /**< Identity of its script file, 0 when the file is missing */
    bool queued;            /**< Waits in the queue to be checked */
    bool loading;           /**< Its TexturePath is set, the load of the image is awaited */
    bool shown;             /**< An entity showed it, (AssetShows, preview), at some point */
    bool deferred;          /**< Left the queue while no entity showed it */
    bool working;           /**< Its work is a unit of the JobGroup of the previews in flight */
    int32_t revision;       /**< TextureStatus.revision before the load that is awaited */
} box_asset_record_t;

/** A render in flight */
typedef struct box_asset_job_t {
    ecs_entity_t entity;    /**< The preview entity */
    ecs_entity_t root;      /**< Scene root of the copy */
    ecs_entity_t subject;   /**< The copy of the instance */
    ecs_world_t *src;       /**< World of the instance while it is copied */
    ecs_entity_t scratch;   /**< Parent of the instance in src while it is copied */
    box_asset_copy_t copy;  /**< The copy, while it is copied */
    ecs_vec_t waits;        /**< ecs_entity_t, entities whose loads the render waits for */
    char *png;              /**< The image file */
    char *error;            /**< What evaluating the declaration logged, NULL for nothing */
    uint64_t key;           /**< Hash of the source of the image */
    box_asset_stage_t stage; /**< Stage of the render */
    bool sphere;            /**< The copy draws nothing of its own and shows its material on a
                             *   sphere */
    int32_t frames;         /**< Frames in the stage */
} box_asset_job_t;

/** State of the previews of a world */
typedef struct box_asset_previews_t {
    ecs_map_t records;      /**< Preview entity to box_asset_record_t* */
    ecs_map_t ids;          /**< Hash of a file and path to the preview entity made for them */
    ecs_map_t contexts;     /**< Hash of a file to its box_asset_context_t* */
    ecs_vec_t queue;        /**< ecs_entity_t, previews to check */
    ecs_vec_t jobs;         /**< box_asset_job_t, renders in flight */
    box_asset_eval_t eval;  /**< The world of the previews */
    int32_t watch;          /**< Kind of the files the previews watch */
    ecs_entity_t scenes;    /**< Parent of the scenes of the renders */
    ecs_entity_t previews;  /**< Parent of the preview entities, BOX_ASSET_PREVIEWS */
    ecs_entity_t group;     /**< JobGroup of the previews, 0 until a preview is worked on */
} box_asset_previews_t;

/** Singleton that owns the state of the previews of a world */
typedef struct AssetPreviews {
    box_asset_previews_t *previews; /**< The state */
} AssetPreviews;

static ECS_COMPONENT_DECLARE(AssetPreviews);
ECS_COMPONENT_DECLARE(AssetPreviewStatus);
ECS_TAG_DECLARE(AssetShows);

/** Free a render in flight, not its entities.
 *
 * @param job The render
 */
static void box_asset_job_free(
    box_asset_job_t *job)
{
    if (job->src) {
        box_asset_copy_fini(&job->copy);
        job->src = NULL;
    }

    ecs_vec_fini_t(NULL, &job->waits, ecs_entity_t);
    ecs_os_free(job->png);
    ecs_os_free(job->error);
}

/** Free the state of the previews of a world.
 *
 * @param ptr The box_asset_previews_t
 */
static void box_asset_previews_free(
    void *ptr)
{
    box_asset_previews_t *p = ptr;
    int32_t i;
    ecs_map_iter_t it = ecs_map_iter(&p->records);
    while (ecs_map_next(&it)) {
        ecs_os_free(ecs_map_ptr(&it));
    }

    for (i = 0; i < ecs_vec_count(&p->jobs); i ++) {
        box_asset_job_free(ecs_vec_get_t(&p->jobs, box_asset_job_t, i));
    }

    box_asset_eval_fini(&p->eval);
    box_asset_contexts_fini(&p->contexts);
    ecs_map_fini(&p->records);
    ecs_map_fini(&p->ids);
    ecs_vec_fini_t(NULL, &p->queue, ecs_entity_t);
    ecs_vec_fini_t(NULL, &p->jobs, box_asset_job_t);
    ecs_os_free(p);
}

/** Get the state of the previews of a world.
 *
 * @param world The world
 * @return The state
 */
static box_asset_previews_t* box_asset_previews_get(
    const ecs_world_t *world)
{
    const AssetPreviews *p = ecs_singleton_get(world, AssetPreviews);

    return p ? p->previews : NULL;
}

/** Get the record of a preview entity, created when it has none.
 *
 * @param p The state of the previews
 * @param e The preview entity
 * @return The record
 */
static box_asset_record_t* box_asset_record(
    box_asset_previews_t *p,
    ecs_entity_t e)
{
    box_asset_record_t *result = ecs_map_get_deref(&p->records, box_asset_record_t, e);
    if (!result) {
        result = ecs_os_calloc_t(box_asset_record_t);
        result->entity = e;
        ecs_map_insert_ptr(&p->records, e, result);
    }

    return result;
}

/** Queue a preview entity to be checked against its source.
 *
 * @param p The state of the previews
 * @param e The preview entity
 */
static void box_asset_enqueue(
    box_asset_previews_t *p,
    ecs_entity_t e)
{
    box_asset_record_t *r = box_asset_record(p, e);
    r->deferred = false;
    if (!r->queued) {
        r->queued = true;
        ecs_vec_append_t(NULL, &p->queue, ecs_entity_t)[0] = e;
    }
}

/** Count the work of a preview as a unit of the JobGroup of the previews, once until it ends.
 *
 * @param world The world
 * @param p The state of the previews
 * @param r The record of the preview entity
 */
static void box_asset_work_begin(
    ecs_world_t *world,
    box_asset_previews_t *p,
    box_asset_record_t *r)
{
    if (!p->group) {
        p->group = box_task_group(world, BOX_ASSET_PREVIEW_TASK, false);
    }

    if (!r->working) {
        box_task_submit(world, p->group, r->entity, 1);
        r->working = true;
    }
}

/** End the unit of the JobGroup of the previews of a preview that is worked on: its image is
 * shown, it failed, or the work stopped because no entity shows it any longer.
 *
 * @param world The world
 * @param p The state of the previews
 * @param r The record of the preview entity
 * @param error Why the preview failed, NULL when it did not fail
 */
static void box_asset_work_end(
    ecs_world_t *world,
    box_asset_previews_t *p,
    box_asset_record_t *r,
    const char *error)
{
    if (r->working) {
        box_task_finish(world, p->group, r->entity, error);
        r->working = false;
    }
}

/** Get the seconds since a time.
 *
 * @param start The time
 * @return The seconds
 */
static double box_asset_elapsed(
    const ecs_time_t *start)
{
    ecs_time_t t = *start;

    return ecs_time_measure(&t);
}

/** Check whether an entity shows a preview, (AssetShows, preview).
 *
 * @param world The world
 * @param e The preview entity
 * @return Whether an entity has the pair
 */
static bool box_asset_shown(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return ecs_count_id(world, ecs_pair(AssetShows, e)) > 0;
}

/** Set the status of a preview.
 *
 * @param world The world
 * @param e The preview entity
 * @param state The state
 * @param error Why it failed, NULL unless it failed
 */
static void box_asset_status(
    ecs_world_t *world,
    ecs_entity_t e,
    LoadState state,
    const char *error)
{
    const AssetPreviewStatus *prev = ecs_get(world, e, AssetPreviewStatus);
    box_asset_previews_t *p = box_asset_previews_get(world);
    box_asset_record_t *r = p ? ecs_map_get_deref(&p->records, box_asset_record_t, e) : NULL;
    int32_t revision = prev ? prev->revision : 0;
    if (r && state != LoadPending) {
        box_asset_work_end(world, p, r, state == LoadFailed ? error : NULL);
    }

    if (prev && prev->state == state && state != LoadReady &&
        !strcmp(prev->error ? prev->error : "", error ? error : ""))
    {
        goto done;
    }

    ecs_set(world, e, AssetPreviewStatus, {
        .state = state,
        .revision = revision + (state == LoadReady),
        .error = ECS_CONST_CAST(char*, error)
    });
done:
    return;
}

/** Check whether two paths name the same file.
 *
 * @param a The first path
 * @param b The second path
 * @return Whether they are equal or both are found and are one file
 */
static bool box_asset_same_file(
    const char *a,
    const char *b)
{
    char *la = a && b && strcmp(a, b) ? box_file_locate_cwd(a) : NULL;
    char *lb = la ? box_file_locate_cwd(b) : NULL;
    struct stat sa, sb;
    bool result = a && b && (!strcmp(a, b) || (lb && !stat(la, &sa) && !stat(lb, &sb) &&
        sa.st_ino != 0 && sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino));
    ecs_os_free(la);
    ecs_os_free(lb);

    return result;
}

/** Find a template or prefab of a file in a world.
 *
 * @param world The world
 * @param file The file that must declare it
 * @param path Path of the template or prefab
 * @param code Receives the code of the script that declares it, NULL when not found
 * @return The template or prefab, 0 when the world has none that the file declares
 */
static ecs_entity_t box_asset_find(
    ecs_world_t *world,
    const char *file,
    const char *path,
    const char **code)
{
    ecs_entity_t e = ecs_lookup(world, path);
    const EcsScript *t = e ? ecs_get(world, e, EcsScript) : NULL;
    bool kind = e && ((t && t->template_) || ecs_has_id(world, e, EcsPrefab));
    ecs_entity_t owner = kind ? ecs_script_entity_owner(world, e) : 0;
    const EcsScript *sc = owner ? ecs_get(world, owner, EcsScript) : NULL;
    ecs_entity_t result = 0;
    code[0] = NULL;
    if (sc && box_asset_same_file(sc->filename, file)) {
        result = e;
        code[0] = sc->code;
    }

    return result;
}

/** Hash the source of the image of a preview.
 *
 * @param file The file
 * @param path Path of the template or prefab
 * @param code The code of the file
 * @param context Hash of the code of the files loaded before the file, 0 for none
 * @return The hash
 */
static uint64_t box_asset_key(
    const char *file,
    const char *path,
    const char *code,
    uint64_t context)
{
    uint64_t h = box_hash_bytes(BOX_HASH_SEED, BOX_ASSET_PREVIEW_VERSION,
        ecs_os_strlen(BOX_ASSET_PREVIEW_VERSION) + 1);
    int32_t size = BOX_ASSET_PREVIEW_SIZE;
    h = box_hash_bytes(h, &size, ECS_SIZEOF(size));
    h = box_hash_bytes(h, file, ecs_os_strlen(file) + 1);
    h = box_hash_bytes(h, path, ecs_os_strlen(path) + 1);
    h = box_hash_bytes(h, &context, ECS_SIZEOF(context));

    return box_hash_bytes(h, code ? code : "", code ? ecs_os_strlen(code) : 0);
}

/** Hash the identity of a file, the same for every path of the file.
 *
 * @param path The file
 * @return The hash, 0 when the file is not found
 */
static uint64_t box_asset_file_id(
    const char *path)
{
    char *located = path ? box_file_locate_cwd(path) : NULL;
    struct stat st;
    uint64_t result = 0;
    if (located && !stat(located, &st)) {
        uint64_t id[2] = { (uint64_t)st.st_dev, (uint64_t)st.st_ino };
        result = box_hash_bytes(BOX_HASH_SEED, id, ECS_SIZEOF(id));
    }

    ecs_os_free(located);

    return result;
}

/** Get the image file of a hash, in the folder of the images next to the script file.
 *
 * @param key The hash
 * @param located The script file as it is found from the working directory
 * @return The file, owned by the caller
 */
static char* box_asset_png(
    uint64_t key,
    const char *located)
{
    const char *slash = strrchr(located, '/');
    int32_t len = slash ? (int32_t)(slash - located) : 0;

    return flecs_asprintf("%.*s%s%s/%016llx.png", len, located, slash ? "/" : "",
        BOX_ASSET_PREVIEW_DIR, (unsigned long long)key);
}

/** Show an image on a preview entity, and remove the image of an older source it showed.
 *
 * @param world The world
 * @param r The record of the preview entity
 * @param key Hash of the source of the image
 * @param png The image file
 */
static void box_asset_show(
    ecs_world_t *world,
    box_asset_record_t *r,
    uint64_t key,
    const char *png)
{
    const TexturePath *prev = ecs_get(world, r->entity, TexturePath);
    const TextureStatus *status = ecs_get(world, r->entity, TextureStatus);
    if (prev && prev->path && strcmp(prev->path, png) && r->key && r->key != key) {
        remove(prev->path);
    }

    r->key = key;
    r->loading = true;
    r->revision = status ? status->revision : 0;
    ecs_set(world, r->entity, TexturePath, { .path = ECS_CONST_CAST(char*, png) });
}

/** Create a folder and the folders above it.
 *
 * @param path The folder
 */
static void box_asset_mkdir(
    const char *path)
{
    char *buf = ecs_os_strdup(path);
    struct stat st;
    char *p;
    for (p = buf + 1; *p; p ++) {
        if (*p == '/') {
            *p = '\0';
            if (stat(buf, &st)) {
                mkdir(buf, 0755);
            }

            *p = '/';
        }
    }

    if (stat(buf, &st)) {
        mkdir(buf, 0755);
    }

    ecs_os_free(buf);
}

/** Instantiate a template or prefab under a parent at the origin, with the default values of
 * the props of a template.
 *
 * @param world The world
 * @param parent The parent
 * @param kind The template or prefab
 * @return The instance
 */
static ecs_entity_t box_asset_instantiate(
    ecs_world_t *world,
    ecs_entity_t parent,
    ecs_entity_t kind)
{
    ecs_entity_t result = ecs_new_w_pair(world, EcsChildOf, parent);
    ecs_set(world, result, Position, {0, 0, 0});
    if (ecs_has_id(world, kind, EcsPrefab)) {
        ecs_add_pair(world, result, EcsIsA, kind);
    } else {
        ecs_add_id(world, result, kind);
    }

    return result;
}

/** Add the lights of the rig of a preview to its scene: a key light from the upper right of
 * the camera and a dimmer fill light from the other side.
 *
 * @param world The world
 * @param root The scene root
 */
static void box_asset_rig(
    ecs_world_t *world,
    ecs_entity_t root)
{
    ecs_entity_t key = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_entity_t fill = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, key, Rotation, {0.8f, 2.2f, 0.0f});
    ecs_set(world, key, DirectionalLight, {.intensity = 5.0f});
    ecs_set(world, fill, Rotation, {0.35f, -0.9f, 0.0f});
    ecs_set(world, fill, DirectionalLight, {.intensity = 2.0f});
}

/** Get the file that keeps why the preview of a source failed, next to its image.
 *
 * @param png The image file of the source
 * @return The file, owned by the caller
 */
static char* box_asset_failure_file(
    const char *png)
{
    ecs_size_t len = ecs_os_strlen(png);

    return flecs_asprintf("%.*s.txt", len > 4 ? len - 4 : len, png);
}

/** Fail a preview, and keep why with its image when the source fails the same way every time.
 *
 * @param world The world
 * @param r The record of the preview entity
 * @param key Hash of the source
 * @param png The image file of the source, NULL to not keep why
 * @param error Why it failed
 */
static void box_asset_fail(
    ecs_world_t *world,
    box_asset_record_t *r,
    uint64_t key,
    const char *png,
    const char *error)
{
    char *file = png ? box_asset_failure_file(png) : NULL;
    char *slash = file ? strrchr(file, '/') : NULL;
    FILE *f;
    if (slash) {
        slash[0] = '\0';
        box_asset_mkdir(file);
        slash[0] = '/';
    }

    f = file ? fopen(file, "wb") : NULL;
    if (f) {
        fputs(error, f);
        fclose(f);
    }

    r->key = key;
    r->loading = false;
    box_asset_status(world, r->entity, LoadFailed, error);
    ecs_os_free(file);
}

/** Fail a preview whose source failed before, as the file kept with its image says.
 *
 * @param world The world
 * @param r The record of the preview entity
 * @param key Hash of the source
 * @param png The image file of the source
 * @return Whether the source failed before
 */
static bool box_asset_failed(
    ecs_world_t *world,
    box_asset_record_t *r,
    uint64_t key,
    const char *png)
{
    char *file = box_asset_failure_file(png);
    char *error = box_file_read(file, 64 * 1024, NULL);
    bool result = error != NULL;
    if (result) {
        r->key = key;
        r->loading = false;
        box_asset_status(world, r->entity, LoadFailed, error);
    }

    ecs_os_free(error);
    ecs_os_free(file);

    return result;
}

/** Keep what a step of a render logged in the world of the previews as the error of the render,
 * when it has none yet.
 *
 * @param job The render
 * @param log The log, which this frees
 */
static void box_asset_job_log(
    box_asset_job_t *job,
    char *log)
{
    if (log && log[0] && !job->error) {
        job->error = log;
        log = NULL;
    }

    ecs_os_free(log);
}

/** Start the render of a template or prefab: instantiate it and make the copy of the instance in
 * a private scene, whose components the frames that follow copy. The scene has the mesh shaders
 * of the default scene, and the features its shapes lose are not logged.
 *
 * @param world The world
 * @param p The state of the previews
 * @param job The render, whose root, subject and copy are set, and its error to what the
 * instance logged in the world of the previews
 * @param src The world of the template or prefab
 * @param kind The template or prefab
 * @return 0, else the entities of an instance with more than BOX_ASSET_PREVIEW_ENTITIES
 */
static int32_t box_asset_build(
    ecs_world_t *world,
    box_asset_previews_t *p,
    box_asset_job_t *job,
    ecs_world_t *src,
    ecs_entity_t kind)
{
    ecs_entity_t scratch = src == world
        ? ecs_new_w_pair(src, EcsChildOf, p->scenes) : ecs_new(src);
    ecs_entity_t instance;
    int32_t i, count, result = 0;
    const box_render_variant_t *variants;
    ecs_vec_t errors;
    if (src != world) {
        box_asset_log_start(&errors);
    }

    instance = box_asset_instantiate(src, scratch, kind);
    count = box_asset_copy_count(src, instance, BOX_ASSET_PREVIEW_ENTITIES);
    if (count > BOX_ASSET_PREVIEW_ENTITIES) {
        ecs_delete(src, scratch);
        result = count;
    }

    if (src != world) {
        box_asset_job_log(job, box_asset_log_stop(&errors));
    }

    if (result) {
        goto done;
    }

    variants = box_render_variants_of(world, 0, &count);
    job->root = ecs_new_w_pair(world, EcsChildOf, p->scenes);
    ecs_set(world, job->root, Scene, {0});
    box_render_variants_quiet_scene(world, job->root);
    for (i = 0; i < count; i ++) {
        if (variants[i].entity && !variants[i].desc.impostors) {
            ecs_set_ptr(world, ecs_new_w_pair(world, EcsChildOf, job->root), MeshShader,
                &variants[i].desc);
        }
    }

    box_asset_rig(world, job->root);
    box_asset_copy_init(&job->copy, src, world, job->root);
    job->subject = box_asset_copy_tree(&job->copy, instance, job->root);
    job->src = src;
    job->scratch = scratch;
    job->stage = BoxAssetCopy;
done:
    return result;
}

/** Copy the components of the next entities of the copy of a render, and let the copy settle
 * once every entity has them.
 *
 * @param world The world
 * @param job The render, in the copy stage
 * @param count Most entities whose components are copied
 */
static void box_asset_copy(
    ecs_world_t *world,
    box_asset_job_t *job,
    int32_t count)
{
    bool other = job->src != world, copied;
    ecs_vec_t errors;
    if (other) {
        box_asset_log_start(&errors);
    }

    copied = box_asset_copy_step(&job->copy, count);
    if (copied) {
        ecs_delete(job->src, job->scratch);
    }

    if (other) {
        box_asset_job_log(job, box_asset_log_stop(&errors));
    }

    if (!copied) {
        goto done;
    }

    job->waits = job->copy.textures;
    ecs_vec_init_t(NULL, &job->copy.textures, ecs_entity_t, 0);
    box_asset_copy_fini(&job->copy);
    job->src = NULL;
    job->scratch = 0;
    ecs_set(world, job->subject, Position, {0, 0, 0});
    job->stage = BoxAssetSettle;
    job->frames = 0;
done:
    return;
}

/** Check whether a render copies from a world.
 *
 * @param p The state of the previews
 * @param src The world
 * @return Whether a render in flight is in the copy stage with src as its source
 */
static bool box_asset_copying(
    const box_asset_previews_t *p,
    const ecs_world_t *src)
{
    bool result = false;
    int32_t i;
    for (i = 0; !result && i < ecs_vec_count(&p->jobs); i ++) {
        const box_asset_job_t *job = ecs_vec_get_t(&p->jobs, box_asset_job_t, i);
        result = job->stage == BoxAssetCopy && job->src == src;
    }

    return result;
}

/** Stop a render in flight and delete its scene, not freeing it.
 *
 * @param world The world
 * @param job The render
 */
static void box_asset_job_stop(
    ecs_world_t *world,
    box_asset_job_t *job)
{
    ecs_vec_t errors;
    if (job->src && job->scratch && ecs_is_alive(job->src, job->scratch)) {
        if (job->src != world) {
            box_asset_log_start(&errors);
        }

        ecs_delete(job->src, job->scratch);
        if (job->src != world) {
            ecs_os_free(box_asset_log_stop(&errors));
        }
    }

    if (job->root && ecs_is_alive(world, job->root)) {
        ecs_delete(world, job->root);
    }

    job->root = 0;
    job->scratch = 0;
}

/** Stop the renders of the previews that an entity showed and none shows any longer, which wait
 * for their copy or to settle, for a preview that is shown.
 *
 * @param world The world
 * @param p The state of the previews
 */
static void box_asset_evict(
    ecs_world_t *world,
    box_asset_previews_t *p)
{
    int32_t i = 0;
    while (i < ecs_vec_count(&p->jobs)) {
        box_asset_job_t *job = ecs_vec_get_t(&p->jobs, box_asset_job_t, i);
        box_asset_record_t *r = ecs_map_get_deref(&p->records, box_asset_record_t, job->entity);
        if (job->stage != BoxAssetCaptured && r && r->shown &&
            !box_asset_shown(world, job->entity))
        {
            r->deferred = true;
            box_asset_work_end(world, p, r, NULL);
            box_asset_job_stop(world, job);
            box_asset_job_free(job);
            ecs_vec_remove_t(&p->jobs, box_asset_job_t, i);
        } else {
            i ++;
        }
    }
}

/** Find the template or prefab of a preview in the world of the previews, once the world loaded
 * its file and the context of the file.
 *
 * @param world The world
 * @param p The state of the previews
 * @param r The record of the preview entity
 * @param req The request of the preview
 * @param key Hash of the source of the preview
 * @param png The image file of the source
 * @param kind Receives the template or prefab, 0 when the step did not find it
 * @return Done when the preview failed, More when a step was done or the world is created again
 * to load the file without the files that redeclare what it declares, Wait when it was found
 */
static box_asset_step_t box_asset_eval_find(
    ecs_world_t *world,
    box_asset_previews_t *p,
    box_asset_record_t *r,
    const AssetPreview *req,
    uint64_t key,
    const char *png,
    ecs_entity_t *kind)
{
    const box_asset_context_t *ctx = box_asset_context_get(world, &p->contexts, req->file);
    box_asset_step_t result = BoxAssetMore;
    const char *code = NULL, *error;
    kind[0] = 0;
    if (!box_asset_eval_step(&p->eval, ctx)) {
        goto done;
    }

    kind[0] = box_asset_find(p->eval.world, req->file, req->path, &code);
    if (kind[0]) {
        result = BoxAssetWait;
    } else if (ecs_lookup(p->eval.world, req->path) && !p->eval.fresh) {
        box_asset_eval_free(&p->eval);
    } else {
        error = box_asset_eval_error(&p->eval, req->file);
        box_asset_fail(world, r, key, png, error ? error : "the file does not declare it");
        result = BoxAssetDone;
    }

done:
    return result;
}

/** Do the work a queued preview needs next: nothing when its image is current, a load when the
 * image of its source is on disk or a failure when the source failed before, else a step of the
 * load of its file into the world of the previews or the start of its render.
 *
 * @param world The world
 * @param p The state of the previews
 * @param e The preview entity
 * @param shown Whether an entity shows the preview, which stops the renders of the previews no
 * entity shows any longer
 * @return What the work did
 */
static box_asset_step_t box_asset_start(
    ecs_world_t *world,
    box_asset_previews_t *p,
    ecs_entity_t e,
    bool shown)
{
    const AssetPreview *req = ecs_get(world, e, AssetPreview);
    box_asset_record_t *r = box_asset_record(p, e);
    const box_asset_context_t *ctx = NULL;
    const char *code = NULL;
    char *file_code = NULL, *png = NULL, *located = NULL;
    ecs_world_t *src = world;
    ecs_entity_t kind = 0;
    box_asset_step_t result = BoxAssetDone;
    box_asset_job_t *job;
    struct stat st;
    uint64_t key;
    int32_t i, count;
    bool full;
    if (!ecs_has(world, e, AssetPreviewStatus)) {
        box_asset_status(world, e, LoadPending, NULL);
    }

    if (!req || !req->file || !req->path || !req->file[0] || !req->path[0]) {
        box_asset_status(world, e, LoadFailed, "a preview needs a file and a path");
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&p->jobs); i ++) {
        if (ecs_vec_get_t(&p->jobs, box_asset_job_t, i)->entity == e) {
            goto done;
        }
    }

    located = box_file_locate_cwd(req->file);
    kind = located ? box_asset_find(world, req->file, req->path, &code) : 0;
    if (located && !kind) {
        file_code = box_file_read(located, 0, NULL);
        code = file_code;
        ctx = box_asset_context_get(world, &p->contexts, req->file);
    }

    if (!code) {
        box_asset_status(world, e, LoadFailed, "the file cannot be read");
        goto done;
    }

    key = box_asset_key(req->file, req->path, code, ctx ? ctx->hash : 0);
    if (ctx) {
        box_asset_context_watch(world, p->watch, ctx, e);
    }

    if (key == r->key && ecs_has(world, e, TexturePath)) {
        goto done;
    }

    png = box_asset_png(key, located);
    if (!stat(png, &st) && st.st_size > 0) {
        box_asset_show(world, r, key, png);
        goto done;
    }

    if (box_asset_failed(world, r, key, png)) {
        goto done;
    }

    box_asset_work_begin(world, p, r);
    if (shown) {
        box_asset_evict(world, p);
    }

    full = ecs_vec_count(&p->jobs) >= BOX_ASSET_PREVIEW_JOBS;
    if (full || box_asset_copying(p, p->eval.world) || box_asset_copying(p, world)) {
        result = BoxAssetWait;
        goto done;
    }

    if (!kind) {
        result = box_asset_eval_find(world, p, r, req, key, png, &kind);
        src = p->eval.world;
        if (!kind) {
            goto done;
        }
    }

    result = BoxAssetDone;
    job = ecs_vec_append_t(NULL, &p->jobs, box_asset_job_t);
    ecs_os_zeromem(job);
    job->entity = e;
    job->key = key;
    job->png = png;
    png = NULL;
    count = box_asset_build(world, p, job, src, kind);
    if (count) {
        char *error = flecs_asprintf("it has more than %d entities, the most a preview renders",
            BOX_ASSET_PREVIEW_ENTITIES);
        box_asset_fail(world, r, key, job->png, error);
        box_asset_job_free(job);
        ecs_vec_remove_last(&p->jobs);
        ecs_os_free(error);
    } else if (src == world) {
        box_asset_copy(world, job, INT32_MAX);
    }

done:
    ecs_os_free(png);
    ecs_os_free(file_code);
    ecs_os_free(located);

    return result;
}

/** Get the bounds of the shapes of a copy.
 *
 * @param world The world
 * @param subject The copy
 * @param min Receives the smallest corner
 * @param max Receives the largest corner
 * @param pending Receives whether a shape of the copy has a mesh that is not made yet
 * @return Whether a shape of the copy has a mesh
 */
static bool box_asset_bounds(
    ecs_world_t *world,
    ecs_entity_t subject,
    vec3 min,
    vec3 max,
    bool *pending)
{
    const box_mesh_cache_t *cache = box_mesh_cache_of(world);
    ecs_map_t entities;
    ecs_map_iter_t it;
    bool result = false;
    int32_t i;
    glm_vec3_copy((vec3){FLT_MAX, FLT_MAX, FLT_MAX}, min);
    glm_vec3_copy((vec3){-FLT_MAX, -FLT_MAX, -FLT_MAX}, max);
    ecs_map_init(&entities, NULL);
    box_cmd_subtree(world, subject, &entities);
    it = ecs_map_iter(&entities);
    while (ecs_map_next(&it)) {
        ecs_entity_t e = ecs_map_key(&it);
        const ShapeMesh *shape = ecs_get(world, e, ShapeMesh);
        WorldTransform t_buf;
        vec3 corners[8];
        if (box_cmd_render_corners(cache, shape, box_transform_world(world, e, &t_buf), corners)) {
            for (i = 0; i < 8; i ++) {
                glm_vec3_minv(min, corners[i], min);
                glm_vec3_maxv(max, corners[i], max);
            }

            result = true;
        } else if (shape && shape->mesh) {
            pending[0] = true;
        }
    }

    ecs_map_fini(&entities);

    return result;
}

/** Check whether an entity has a component of the materials, which a template or prefab that
 * draws nothing has when it is a material.
 *
 * @param world The world
 * @param e The entity
 * @return Whether one of its components is of box.material
 */
static bool box_asset_has_material(
    ecs_world_t *world,
    ecs_entity_t e)
{
    const ecs_type_t *type = ecs_get_type(world, e);
    bool result = false;
    int32_t i;
    for (i = 0; type && !result && i < type->count; i ++) {
        char *path = ECS_IS_PAIR(type->array[i]) ? NULL : ecs_get_path(world, type->array[i]);
        result = path && !strncmp(path, "box.material.", 13);
        ecs_os_free(path);
    }

    return result;
}

/** Get the distance from a point a camera looks at along a direction at which the camera sees
 * the corners of the bounds of a copy, with the margin around them.
 *
 * @param min Smallest corner of the bounds
 * @param max Largest corner of the bounds
 * @param target The point
 * @param dir Unit direction from the point to the camera
 * @param right Unit direction of the right of the image
 * @param top Unit direction of the top of the image
 * @return The distance
 */
static float box_asset_distance(
    const vec3 min,
    const vec3 max,
    const vec3 target,
    vec3 dir,
    vec3 right,
    vec3 top)
{
    float slope = tanf(glm_rad(BOX_ASSET_PREVIEW_FOV) * 0.5f), result = 0;
    int32_t i;
    for (i = 0; i < 8; i ++) {
        vec3 p = {(i & 1) ? max[0] : min[0], (i & 2) ? max[1] : min[1],
            (i & 4) ? max[2] : min[2]};
        glm_vec3_sub(p, (float*)target, p);
        float side = glm_max(fabsf(glm_vec3_dot(p, right)), fabsf(glm_vec3_dot(p, top)));
        result = glm_max(result,
            glm_vec3_dot(p, dir) + BOX_ASSET_PREVIEW_MARGIN * side / slope);
    }

    return result;
}

/** Find the point a camera that looks along a direction looks at and its distance from it, so
 * the corners of the bounds of a copy fill the image, centered, with the margin around them.
 *
 * @param min Smallest corner of the bounds
 * @param max Largest corner of the bounds
 * @param dir Unit direction from the point to the camera
 * @param target Receives the point
 * @return The distance
 */
static float box_asset_fit(
    const vec3 min,
    const vec3 max,
    vec3 dir,
    vec3 target)
{
    vec3 right, top, up = {0.0f, 1.0f, 0.0f};
    float distance;
    int32_t i, pass;
    glm_vec3_crossn(up, dir, right);
    glm_vec3_cross(dir, right, top);
    glm_vec3_center((float*)min, (float*)max, target);
    for (pass = 0; pass < 4; pass ++) {
        vec2 lo = {FLT_MAX, FLT_MAX}, hi = {-FLT_MAX, -FLT_MAX};
        distance = box_asset_distance(min, max, target, dir, right, top);
        for (i = 0; i < 8; i ++) {
            vec3 p = {(i & 1) ? max[0] : min[0], (i & 2) ? max[1] : min[1],
                (i & 4) ? max[2] : min[2]};
            glm_vec3_sub(p, target, p);
            float depth = glm_max(distance - glm_vec3_dot(p, dir), 1e-4f);
            vec2 at = {glm_vec3_dot(p, right) / depth, glm_vec3_dot(p, top) / depth};
            glm_vec2_minv(lo, at, lo);
            glm_vec2_maxv(hi, at, hi);
        }

        glm_vec3_muladds(right, (lo[0] + hi[0]) * 0.5f * distance, target);
        glm_vec3_muladds(top, (lo[1] + hi[1]) * 0.5f * distance, target);
    }

    return box_asset_distance(min, max, target, dir, right, top);
}

/** Request the capture of a render, framed at a three quarter view from the bounds of the copy.
 * The corners of the bounds fit the image, and the sphere that shows a material fills it.
 *
 * @param world The world
 * @param job The render
 * @param min Smallest corner of the bounds
 * @param max Largest corner of the bounds
 */
static void box_asset_capture(
    ecs_world_t *world,
    box_asset_job_t *job,
    vec3 min,
    vec3 max)
{
    vec3 center, mid, eye, dir = {0.82f, 0.55f, 0.82f}, up = {0.0f, 1.0f, 0.0f};
    mat4 view;
    char *slash = strrchr(job->png, '/');
    float radius = glm_vec3_distance(min, max) * 0.5f, distance;
    radius = glm_max(radius, BOX_ASSET_PREVIEW_RADIUS);
    glm_vec3_center(min, max, mid);
    glm_vec3_normalize(dir);
    if (job->sphere) {
        glm_vec3_copy(mid, center);
        distance = BOX_ASSET_PREVIEW_MARGIN * glm_max((max[0] - min[0]) * 0.5f,
            BOX_ASSET_PREVIEW_RADIUS) / sinf(glm_rad(BOX_ASSET_PREVIEW_FOV) * 0.5f);
    } else {
        distance = glm_max(box_asset_fit(min, max, dir, center), BOX_ASSET_PREVIEW_RADIUS /
            sinf(glm_rad(BOX_ASSET_PREVIEW_FOV) * 0.5f));
    }

    glm_vec3_scale(dir, distance, eye);
    glm_vec3_add(center, eye, eye);
    glm_lookat(eye, center, up, view);
    if (slash) {
        *slash = '\0';
        box_asset_mkdir(job->png);
        *slash = '/';
    }

    box_render_capture_desc_t desc = {
        .camera_data = {
            .fov = BOX_ASSET_PREVIEW_FOV,
            .near_ = glm_max((distance - radius - glm_vec3_distance(center, mid)) * 0.5f,
                0.01f)
        },
        .scene = job->root,
        .clear = { .enabled = true, .color = { 0, 0, 0, 0 } },
        .width = BOX_ASSET_PREVIEW_SIZE,
        .height = BOX_ASSET_PREVIEW_SIZE,
        .path = job->png
    };

    glm_mat4_inv(view, desc.transform);
    box_render_capture(world, &desc);
}

/** Check whether an entity a copy refers to still loads.
 *
 * @param world The world
 * @param waits The entities
 * @return Whether one of them has a TextureStatus that is pending
 */
static bool box_asset_loading(
    ecs_world_t *world,
    const ecs_vec_t *waits)
{
    bool result = false;
    int32_t i;
    for (i = 0; !result && i < ecs_vec_count(waits); i ++) {
        ecs_entity_t e = *ecs_vec_get_t(waits, ecs_entity_t, i);
        const TextureStatus *s = ecs_is_alive(world, e) ? ecs_get(world, e, TextureStatus) : NULL;
        result = s && s->state == LoadPending;
    }

    return result;
}

/** Advance a render in flight.
 *
 * @param world The world
 * @param p The state of the previews
 * @param job The render
 * @return Whether the render is done
 */
static bool box_asset_job_step(
    ecs_world_t *world,
    box_asset_previews_t *p,
    box_asset_job_t *job)
{
    bool alive = ecs_is_alive(world, job->entity);
    bool done = !alive, pending = false, framed;
    struct stat st;
    vec3 min, max;
    job->frames ++;
    if (done) {
        goto done;
    }

    if (job->stage == BoxAssetCopy) {
        box_asset_copy(world, job, BOX_ASSET_PREVIEW_COPY);
    } else if (job->stage == BoxAssetSettle) {
        if (job->frames < BOX_ASSET_PREVIEW_SETTLE || (job->frames < BOX_ASSET_PREVIEW_TEXTURE_WAIT
            && box_asset_loading(world, &job->waits)))
        {
            goto done;
        }

        framed = box_asset_bounds(world, job->subject, min, max, &pending);
        if (pending && job->frames < BOX_ASSET_PREVIEW_TEXTURE_WAIT) {
            goto done;
        }

        if (!framed) {
            if (!job->sphere && box_asset_has_material(world, job->subject)) {
                ecs_set(world, job->subject, Sphere, {
                    .segments = 48, .smooth = true, .radius = 0.5f });
                job->sphere = true;
                job->frames = 0;
            } else {
                box_asset_status(world, job->entity, LoadFailed,
                    job->error ? job->error : "it has nothing to draw");
                done = true;
            }

            goto done;
        }

        box_asset_capture(world, job, min, max);
        job->stage = BoxAssetCaptured;
        job->frames = 0;
    } else if (!stat(job->png, &st) && st.st_size > 0) {
        box_asset_show(world, box_asset_record(p, job->entity), job->key, job->png);
        done = true;
    } else if (job->frames > BOX_ASSET_PREVIEW_WRITE_WAIT) {
        box_asset_status(world, job->entity, LoadFailed, "the image was not written");
        done = true;
    }

done:
    if (done || (job->stage == BoxAssetCaptured && job->frames > 0)) {
        box_asset_job_stop(world, job);
    }

    return done;
}

/** Mark the previews whose image loaded ready. The file watch of textures stops watching the
 * image, which is a cache: the preview renders it again, a change of it is no edit to load.
 *
 * @param world The world
 * @param p The state of the previews
 */
static void box_asset_loads(
    ecs_world_t *world,
    box_asset_previews_t *p)
{
    box_textures_t *t = box_textures_get(world);
    ecs_map_iter_t it = ecs_map_iter(&p->records);
    while (ecs_map_next(&it)) {
        box_asset_record_t *r = ecs_map_ptr(&it);
        const TextureStatus *s = r->loading && ecs_is_alive(world, r->entity)
            ? ecs_get(world, r->entity, TextureStatus) : NULL;
        if (s && s->state == LoadReady && s->revision > r->revision) {
            r->loading = false;
            if (t) {
                box_file_watch_clear(world, t->watch, r->entity);
            }

            box_asset_status(world, r->entity, LoadReady, NULL);
        } else if (s && s->state == LoadFailed) {
            r->loading = false;
            box_asset_status(world, r->entity, LoadFailed, s->error);
        }
    }
}

/** Find the queued preview to work on next: the first one an entity shows, else the first one
 * no entity ever showed. One that an entity showed and none shows any longer leaves the queue,
 * showing it again queues it.
 *
 * @param world The world
 * @param p The state of the previews
 * @param shown Receives whether an entity shows the preview
 * @return The preview entity, 0 when the queue has none to work on
 */
static ecs_entity_t box_asset_next(
    ecs_world_t *world,
    box_asset_previews_t *p,
    bool *shown)
{
    ecs_entity_t result = 0;
    int32_t i = 0;
    shown[0] = false;
    while (!shown[0] && i < ecs_vec_count(&p->queue)) {
        ecs_entity_t e = *ecs_vec_get_t(&p->queue, ecs_entity_t, i);
        box_asset_record_t *r = ecs_is_alive(world, e) ? box_asset_record(p, e) : NULL;
        bool is_shown = r && box_asset_shown(world, e);
        if (!r || (r->shown && !is_shown)) {
            if (r) {
                r->queued = false;
                r->deferred = true;
                box_asset_work_end(world, p, r, NULL);
            }

            ecs_vec_remove_ordered_t(&p->queue, ecs_entity_t, i);
        } else {
            if (is_shown || !result) {
                result = e;
                shown[0] = is_shown;
            }

            i ++;
        }
    }

    return result;
}

/** Take a preview entity out of the queue.
 *
 * @param p The state of the previews
 * @param e The preview entity
 */
static void box_asset_dequeue(
    box_asset_previews_t *p,
    ecs_entity_t e)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&p->queue); i ++) {
        if (*ecs_vec_get_t(&p->queue, ecs_entity_t, i) == e) {
            ecs_vec_remove_ordered_t(&p->queue, ecs_entity_t, i);
            break;
        }
    }

    box_asset_record(p, e)->queued = false;
}

/** Advance the renders in flight, do the work of queued previews within the budget of a frame,
 * the shown ones first and at most one load or render start, and load the images that were
 * written.
 *
 * @param it The iterator of the system
 */
static void BoxAssetPreviews(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_asset_previews_t *p = box_asset_previews_get(world);
    ecs_time_t start = {0};
    int32_t i = 0;
    bool more = true;
    ecs_time_measure(&start);
    while (i < ecs_vec_count(&p->jobs)) {
        box_asset_job_t *job = ecs_vec_get_t(&p->jobs, box_asset_job_t, i);
        if (box_asset_job_step(world, p, job)) {
            box_asset_job_free(job);
            ecs_vec_remove_t(&p->jobs, box_asset_job_t, i);
        } else {
            i ++;
        }
    }

    while (more && box_asset_elapsed(&start) < BOX_ASSET_PREVIEW_BUDGET) {
        bool shown;
        ecs_entity_t e = box_asset_next(world, p, &shown);
        int32_t jobs = ecs_vec_count(&p->jobs);
        box_asset_step_t step = e ? box_asset_start(world, p, e, shown) : BoxAssetWait;
        if (step == BoxAssetDone) {
            box_asset_dequeue(p, e);
        }

        more = step == BoxAssetDone && ecs_vec_count(&p->jobs) == jobs;
    }

    box_asset_loads(world, p);
    if (p->eval.world && !box_asset_copying(p, p->eval.world) &&
        ++ p->eval.idle > BOX_ASSET_PREVIEW_IDLE)
    {
        box_asset_eval_free(&p->eval);
    }
}

/** Queue a preview whose request was set, and watch its file.
 *
 * @param it The iterator of the observer
 */
static void BoxAssetPreviewOnSet(
    ecs_iter_t *it)
{
    box_asset_previews_t *p = box_asset_previews_get(it->world);
    const AssetPreview *req = ecs_field(it, AssetPreview, 0);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        char *located = req[i].file ? box_file_locate_cwd(req[i].file) : NULL;
        box_file_stamp_t stamp;
        box_file_watch_clear(it->world, p->watch, it->entities[i]);
        if (located) {
            box_file_stamp(located, &stamp);
            box_file_watch_add(it->world, p->watch, it->entities[i], located, &stamp);
        }

        box_asset_record(p, it->entities[i])->file = box_asset_file_id(located);
        box_asset_enqueue(p, it->entities[i]);
        ecs_os_free(located);
    }
}

/** Forget a preview whose request was removed.
 *
 * @param it The iterator of the observer
 */
static void BoxAssetPreviewOnRemove(
    ecs_iter_t *it)
{
    box_asset_previews_t *p = box_asset_previews_get(it->world);
    int32_t i;
    for (i = 0; p && i < it->count; i ++) {
        box_asset_record_t *r = ecs_map_get_deref(
            &p->records, box_asset_record_t, it->entities[i]);
        box_file_watch_clear(it->world, p->watch, it->entities[i]);
        ecs_map_val_t *id = r && r->id ? ecs_map_get(&p->ids, r->id) : NULL;
        if (id && (ecs_entity_t)*id == it->entities[i]) {
            ecs_map_remove(&p->ids, r->id);
        }

        if (r) {
            if (!ecs_is_fini(it->world)) {
                box_asset_work_end(it->world, p, r, NULL);
            }

            ecs_os_free(r);
            ecs_map_remove(&p->records, it->entities[i]);
        }
    }
}

/** Queue the previews of the files of a script whose code was set, which may be the code of a
 * template or prefab they show.
 *
 * @param it The iterator of the observer
 */
static void BoxAssetScriptOnSet(
    ecs_iter_t *it)
{
    box_asset_previews_t *p = box_asset_previews_get(it->world);
    const EcsScript *scripts = ecs_field(it, EcsScript, 0);
    int32_t i;
    for (i = 0; p && ecs_map_count(&p->records) && i < it->count; i ++) {
        ecs_map_iter_t rit = ecs_map_iter(&p->records);
        uint64_t file = scripts[i].filename && !scripts[i].template_
            ? box_asset_file_id(scripts[i].filename) : 0;
        while (file && ecs_map_next(&rit)) {
            box_asset_record_t *r = ecs_map_ptr(&rit);
            if (r->file == file && ecs_is_alive(it->world, r->entity)) {
                box_asset_enqueue(p, r->entity);
            }
        }
    }
}

/** Queue a preview an entity shows when its image is not current, or when it left the queue
 * while no entity showed it.
 *
 * @param it The iterator of the observer
 */
static void BoxAssetShowsOnAdd(
    ecs_iter_t *it)
{
    box_asset_previews_t *p = box_asset_previews_get(it->world);
    ecs_entity_t e = ecs_pair_second(it->world, ecs_field_id(it, 0));
    box_asset_record_t *r = p && e ? ecs_map_get_deref(&p->records, box_asset_record_t, e) : NULL;
    const AssetPreviewStatus *s = r ? ecs_get(it->world, e, AssetPreviewStatus) : NULL;
    if (r) {
        r->shown = true;
        if (r->deferred || !s || s->state == LoadPending) {
            box_asset_enqueue(p, e);
        }
    }
}

/** Queue a preview whose file changed on disk.
 *
 * @param world The world
 * @param ctx Unused
 * @param owner The preview entity
 */
static void box_asset_file_changed(
    ecs_world_t *world,
    void *ctx,
    ecs_entity_t owner)
{
    box_asset_previews_t *p = box_asset_previews_get(world);
    (void)ctx;
    if (p && ecs_is_alive(world, owner)) {
        box_asset_enqueue(p, owner);
    }
}

ecs_entity_t box_asset_preview(
    ecs_world_t *world,
    const char *file,
    const char *path)
{
    box_asset_previews_t *p = box_asset_previews_get(world);
    uint64_t h = box_hash_bytes(BOX_HASH_SEED, file ? file : "", ecs_os_strlen(file) + 1);
    char name[32];
    ecs_map_val_t *found;
    ecs_entity_t result = 0;
    if (!p) {
        goto done;
    }

    h = box_hash_bytes(h, path ? path : "", ecs_os_strlen(path) + 1);
    found = ecs_map_get(&p->ids, h);
    result = found && ecs_is_alive(world, (ecs_entity_t)*found) ? (ecs_entity_t)*found : 0;
    if (!result) {
        ecs_os_snprintf(name, ECS_SIZEOF(name), "p%016llx", (unsigned long long)h);
        result = ecs_new_w_pair(world, EcsChildOf, p->previews);
        ecs_set_name(world, result, name);
        ecs_set(world, result, AssetPreview, {
            .file = ECS_CONST_CAST(char*, file),
            .path = ECS_CONST_CAST(char*, path)
        });

        box_asset_status(world, result, LoadPending, NULL);
        box_asset_record(p, result)->id = h;
        ecs_map_ensure(&p->ids, h)[0] = result;
    }

done:
    return result;
}

/** The box.asset.preview function: the preview entity of a template or prefab of a file.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The file and the path
 * @param result Receives the entity
 */
static void box_asset_preview_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(ecs_entity_t*)result->ptr = box_asset_preview(ctx->world,
        box_std_arg_str(argv, 0), box_std_arg_str(argv, 1));
}

void box_asset_preview_init(
    ecs_world_t *world)
{
    ecs_set_name_prefix(world, "Asset");
    ECS_COMPONENT_DEFINE(world, AssetPreviews);
    ECS_COMPONENT_DEFINE(world, AssetPreviewStatus);
    ECS_TAG_DEFINE(world, AssetShows);
    box_types_load_status(world, ecs_id(AssetPreviewStatus));
    ecs_set_name_prefix(world, NULL);
    box_state_hooks(world, AssetPreviews, box_asset_previews_free);

    box_asset_previews_t *p = ecs_os_calloc_t(box_asset_previews_t);
    ecs_map_init(&p->records, NULL);
    ecs_map_init(&p->ids, NULL);
    ecs_map_init(&p->contexts, NULL);
    ecs_vec_init_t(NULL, &p->queue, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &p->jobs, box_asset_job_t, 0);
    ecs_vec_init_t(NULL, &p->eval.files, char*, 0);
    ecs_vec_init_t(NULL, &p->eval.errors, char*, 0);
    ecs_vec_init_t(NULL, &p->eval.scripts, ecs_entity_t, 0);
    p->watch = box_file_watch_kind(world, "previews", box_asset_file_changed, NULL);
    p->scenes = ecs_entity(world, { .name = "scenes" });
    p->previews = ecs_entity(world, { .name = "previews" });
    ecs_singleton_set(world, AssetPreviews, { .previews = p });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "PreviewOnSet" }),
        .query.terms = {{ .id = ecs_id(AssetPreview) }},
        .events = { EcsOnSet },
        .callback = BoxAssetPreviewOnSet
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "PreviewOnRemove" }),
        .query.terms = {{ .id = ecs_id(AssetPreview) }},
        .events = { EcsOnRemove },
        .callback = BoxAssetPreviewOnRemove
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "ShowsOnAdd" }),
        .query.terms = {{ .id = ecs_pair(AssetShows, EcsWildcard) }},
        .events = { EcsOnAdd },
        .callback = BoxAssetShowsOnAdd
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "ScriptOnSet" }),
        .query.terms = {{ .id = ecs_id(EcsScript) }},
        .events = { EcsOnSet },
        .callback = BoxAssetScriptOnSet
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Previews" }),
        .phase = EcsOnStore,
        .run = BoxAssetPreviews,
        .immediate = true
    });

    ecs_function(world, {
        .name = "preview",
        .parent = ecs_get_scope(world),
        .return_type = ecs_id(ecs_entity_t),
        .params = {
            { .name = "file", .type = ecs_id(ecs_string_t) },
            { .name = "path", .type = ecs_id(ecs_string_t) }
        },
        .callback = box_asset_preview_fn
    });
}
