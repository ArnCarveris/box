/**
 * @file PortalStream.c
 * @brief Sectors that stream their content (StreamingSource): the StreamingStatus they go through,
 * the budget of entities a frame, a door that waits for the sector behind it, unloading, portals
 * into a sector that is not loaded and scripts that follow the status.
 *
 * The world is test/assets/portal/stream.flecs: the hall, the vault behind a door, which streams
 * nine entities three a frame, and the annex behind a bare opening.
 */

#include "portal_test.h"
#include "render.h"
#include <box_render_null.h>

/** Load the stream world. No view sees it, so its sectors load only when asked.
 *
 * @return The world
 */
static ecs_world_t* stream_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char *path = box_app_locate("test/assets/portal/stream.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);

    return world;
}

/** Ask a sector to load or unload.
 *
 * @param world The world
 * @param path Path of the sector
 * @param request What to ask
 * @return The sector
 */
static ecs_entity_t stream_request(
    ecs_world_t *world,
    const char *path,
    StreamingRequest request)
{
    ecs_entity_t sector = ecs_lookup(world, path);
    StreamingSource *source = ecs_get_mut(world, sector, StreamingSource);

    test_assert(source != NULL);
    source->request = request;
    ecs_modified(world, sector, StreamingSource);

    return sector;
}

/** Get the status of an entity.
 *
 * @param world The world
 * @param path Path of the entity
 * @return Its status
 */
static StreamingStatus stream_status(
    ecs_world_t *world,
    const char *path)
{
    const StreamingStatus *status = ecs_get(world, ecs_lookup(world, path), StreamingStatus);

    test_assert(status != NULL);

    return *status;
}

/** Count the entities under an entity.
 *
 * @param world The world
 * @param e The entity
 * @return Its descendants
 */
static int32_t stream_under(
    ecs_world_t *world,
    ecs_entity_t e)
{
    int32_t result = 0;
    ecs_iter_t it = ecs_children(world, e);

    while (ecs_children_next(&it)) {
        int32_t i;

        for (i = 0; i < it.count; i ++) {
            result += 1 + stream_under(world, it.entities[i]);
        }
    }

    return result;
}

/** Count the entities of the content of a sector.
 *
 * @param world The world
 * @param path Path of the content
 * @return Its descendants, 0 when it has no content
 */
static int32_t stream_count(
    ecs_world_t *world,
    const char *path)
{
    ecs_entity_t e = ecs_lookup(world, path);

    return e ? stream_under(world, e) : 0;
}

/** Run frames until a sector is Loaded.
 *
 * @param world The world
 * @param path Path of the sector
 */
static void stream_until_loaded(
    ecs_world_t *world,
    const char *path)
{
    int32_t i;

    for (i = 0; i < 20 && stream_status(world, path).state != StreamingStateLoaded; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_int(stream_status(world, path).state, StreamingStateLoaded);
}

/** Move an actor and run two frames, then check the sector it carries.
 *
 * @param world The world
 * @param actor The actor
 * @param z Position z, at x 0
 * @param expect Path of the sector
 */
static void stream_walk(
    ecs_world_t *world,
    ecs_entity_t actor,
    float z,
    const char *expect)
{
    ecs_set(world, actor, Position, {0, 1.5f, z});
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);

    char *path = ecs_get_path(world, ecs_get_target(world, actor, InSector, 0));
    test_str(path, expect);
    ecs_os_free(path);
}

void PortalStream_status_sequence(void) {
    ecs_world_t *world = stream_world();
    StreamingStatus status = stream_status(world, "streaming.vault");
    float last = 0;
    int32_t loading = 0, i;

    test_int(status.state, StreamingStateUnloaded);
    test_flt(status.progress, 0);
    test_int(stream_status(world, "streaming.hall").state, StreamingStateLoaded);

    // Not asked and not seen: it stays unloaded
    ecs_progress(world, 0.1f);
    test_int(stream_status(world, "streaming.vault").state, StreamingStateUnloaded);

    stream_request(world, "streaming.vault", StreamingRequestLoad);
    for (i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
        status = stream_status(world, "streaming.vault");

        if (status.state == StreamingStateLoaded) {
            break;
        }

        test_int(status.state, StreamingStateLoading);
        test_assert(status.progress >= last);
        test_assert(status.progress < 1);
        last = status.progress;
        loading ++;
    }

    test_assert(loading >= 3);
    test_assert(last > 0.5f);
    test_int(status.state, StreamingStateLoaded);
    test_flt(status.progress, 1);
    test_int(stream_count(world, "streaming.vault.content"), 9);
    test_int(stream_count(world, "streaming.vault.content.shelf"), 1);

    ecs_fini(world);
}

void PortalStream_budget_per_frame(void) {
    ecs_world_t *world = stream_world();
    int32_t before = 0, frames = 0, i;

    stream_request(world, "streaming.vault", StreamingRequestLoad);
    for (i = 0; i < 20 && before < 9; i ++) {
        ecs_progress(world, 0.1f);
        int32_t now = stream_count(world, "streaming.vault.content");

        test_assert(now - before <= 3);
        frames += now > before ? 1 : 0;
        before = now;
    }

    test_int(before, 9);
    test_int(frames, 3);

    ecs_fini(world);
}

void PortalStream_door_waits_for_sector(void) {
    ecs_world_t *world = stream_world();
    ecs_entity_t door = ecs_lookup(world, "streaming.hall_vault");
    int32_t i;

    // Asked open, but the vault is not loaded: shut, and its lock left to scripts
    for (i = 0; i < 5; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_flt(ecs_get(world, door, PortalCover)->open, 0);
    ecs_meta_cursor_t cur;
    ecs_value_t copy = portal_test_door_copy(world, door, "locked", &cur);
    test_bool(ecs_meta_get_bool(&cur), false);
    ecs_value_fini(world, &copy);
    test_int(stream_status(world, "streaming.hall_vault").state, StreamingStateUnloaded);

    stream_request(world, "streaming.vault", StreamingRequestLoad);
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);
    test_int(stream_status(world, "streaming.hall_vault").state, StreamingStateLoading);
    test_flt(ecs_get(world, door, PortalCover)->open, 0);

    stream_until_loaded(world, "streaming.vault");
    ecs_progress(world, 0.1f);
    test_int(stream_status(world, "streaming.hall_vault").state, StreamingStateLoaded);

    for (i = 0; i < 12; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_flt(ecs_get(world, door, PortalCover)->open, 1);

    ecs_fini(world);
}

void PortalStream_unload_frees_content(void) {
    ecs_world_t *world = stream_world();
    const box_portal_index_t *index;
    ecs_entity_t hall = ecs_lookup(world, "streaming.hall");
    ecs_entity_t vault = ecs_lookup(world, "streaming.vault");
    ecs_entity_t annex = ecs_lookup(world, "streaming.annex");
    ecs_entity_t content, desk;
    uint32_t code_hall, code_vault, code_annex;

    ecs_progress(world, 0.1f);
    index = box_portal_index(world);
    code_hall = box_sector_owner_code(index->sector, hall);
    code_vault = box_sector_owner_code(index->sector, vault);
    code_annex = box_sector_owner_code(index->sector, annex);
    test_assert(code_vault > BOX_SECTOR_OWNER_OUTDOORS);

    stream_request(world, "streaming.vault", StreamingRequestLoad);
    stream_until_loaded(world, "streaming.vault");
    content = ecs_lookup(world, "streaming.vault.content");
    desk = ecs_lookup(world, "streaming.vault.content.desk");
    test_assert(desk != 0);

    stream_request(world, "streaming.vault", StreamingRequestUnload);
    ecs_progress(world, 0.1f);
    test_int(stream_status(world, "streaming.vault").state, StreamingStateUnloading);
    ecs_progress(world, 0.1f);
    test_int(stream_status(world, "streaming.vault").state, StreamingStateUnloaded);
    test_bool(ecs_is_alive(world, content), false);
    test_bool(ecs_is_alive(world, desk), false);

    // The shell stays: the sector, its door and the meter of its script
    test_bool(ecs_is_alive(world, vault), true);
    test_assert(ecs_lookup(world, "streaming.hall_vault.frame.panel") != 0);
    test_assert(ecs_lookup(world, "streaming.vault.meter") != 0);

    index = box_portal_index(world);
    test_int(box_sector_owner_code(index->sector, hall), code_hall);
    test_int(box_sector_owner_code(index->sector, vault), code_vault);
    test_int(box_sector_owner_code(index->sector, annex), code_annex);

    // Loaded again, it keeps its code too
    stream_request(world, "streaming.vault", StreamingRequestLoad);
    stream_until_loaded(world, "streaming.vault");
    index = box_portal_index(world);
    test_int(box_sector_owner_code(index->sector, vault), code_vault);
    test_int(stream_count(world, "streaming.vault.content"), 9);

    ecs_fini(world);
}

void PortalStream_unloaded_not_traversed(void) {
    ecs_world_t *world = stream_world();
    box_portal_vis_t vis;
    int32_t annex, i;

    ecs_progress(world, 0.1f);
    annex = portal_test_sector(world, "streaming.annex");
    box_portal_vis_init(&vis);

    // The opening is open, but the annex behind it is not loaded: shut and wanted
    test_flt(ecs_get(world, ecs_lookup(world, "streaming.hall_annex"), PortalCover)->open, 1);
    portal_test_traverse(world, &vis, 0, 1.5f, 5, PORTAL_TEST_NORTH);
    test_int(portal_test_entries(&vis, annex), 0);
    test_assert(vis.closed >= 1);
    test_int(ecs_vec_count(&vis.wanted), 1);
    test_int(*ecs_vec_first_t(&vis.wanted, int32_t), annex);

    // Seeing it by a view loads it
    box_portal_index_seen(box_portal_index(world), &vis);
    ecs_progress(world, 0.1f);
    test_int(stream_status(world, "streaming.annex").state, StreamingStateLoading);
    for (i = 0; i < 10; i ++) {
        box_portal_index_seen(box_portal_index(world), &vis);
        ecs_progress(world, 0.1f);
    }

    test_int(stream_status(world, "streaming.annex").state, StreamingStateLoaded);
    portal_test_traverse(world, &vis, 0, 1.5f, 5, PORTAL_TEST_NORTH);
    test_int(portal_test_entries(&vis, annex), 1);
    test_int(ecs_vec_count(&vis.wanted), 0);

    // Unseen and without actors for unload_after (10 s by default), it unloads
    for (i = 0; i < 105; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_int(stream_status(world, "streaming.annex").state, StreamingStateUnloaded);
    portal_test_traverse(world, &vis, 0, 1.5f, 5, PORTAL_TEST_NORTH);
    test_int(portal_test_entries(&vis, annex), 0);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void PortalStream_script_follows_status(void) {
    ecs_world_t *world = stream_world();
    ecs_entity_t meter = ecs_lookup(world, "streaming.vault.meter");
    const Position *p;

    test_assert(meter != 0);
    p = ecs_get(world, meter, Position);
    test_flt(p->x, 0);
    test_flt(p->y, 0);

    stream_request(world, "streaming.vault", StreamingRequestLoad);
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);
    p = ecs_get(world, meter, Position);
    test_flt(p->x, 0);
    test_assert(p->y > 0);
    test_assert(p->y < 1);

    stream_until_loaded(world, "streaming.vault");
    p = ecs_get(world, meter, Position);
    test_flt(p->x, 1);
    test_flt(p->y, 1);

    ecs_fini(world);
}

void PortalStream_walker_stays_out_of_unloaded(void) {
    ecs_world_t *world = stream_world();
    ecs_entity_t actor = ecs_new(world);

    ecs_add(world, actor, PortalActor);
    stream_walk(world, actor, 5, "streaming.hall");
    stream_walk(world, actor, 9, "streaming.hall");

    // Steps through the bare opening while the annex is Unloaded: its portal is shut, and the
    // actor standing in it makes it load
    test_int(stream_status(world, "streaming.annex").state, StreamingStateUnloaded);
    stream_walk(world, actor, 12, "streaming.hall");
    test_int(stream_status(world, "streaming.annex").state, StreamingStateLoading);

    // Once the annex is Loaded, the sector that holds it is looked up
    stream_until_loaded(world, "streaming.annex");
    stream_walk(world, actor, 15, "streaming.annex");

    // Back through the open opening: into the hall
    stream_walk(world, actor, 5, "streaming.hall");

    ecs_fini(world);
}

/** Give the stream world the null backend and a view that culls by portals.
 *
 * @param world The world
 * @param null Receives the backend
 * @param z Z of the eye, at x 0
 * @param yaw Yaw of the camera, PORTAL_TEST_NORTH or _SOUTH
 * @return The camera of the view
 */
static ecs_entity_t stream_view(
    ecs_world_t *world,
    box_render_null_t **null,
    float z,
    float yaw)
{
    *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(*null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, { 0, 1.5f, z });
    ecs_set(world, camera, Rotation, { 0, yaw, 0 });
    ecs_set(world, camera, Camera, { .fov = 60, .near_ = 0.1f, .far_ = 500 });

    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera,
        .culling = { .enabled = true, .portals = true }
    });

    return camera;
}

/** Run a frame and let the backend take its packet.
 *
 * @param world The world
 */
static void stream_frame(
    ecs_world_t *world)
{
    ecs_progress(world, 0.1f);
    box_render_sync(world);
}

/** Count the instances the last packet draws.
 *
 * @param null The backend
 * @return Instances of its batches
 */
static int32_t stream_instances(
    const box_render_null_t *null)
{
    int32_t i, result = 0;

    for (i = 0; i < ecs_vec_count(&null->last.batches); i ++) {
        result += (int32_t)ecs_vec_get_t(
            &null->last.batches, box_render_batch_t, i)->instance_count;
    }

    return result;
}

void PortalStream_view_loads_sector(void) {
    ecs_world_t *world = stream_world();
    box_render_null_t *null;
    ecs_entity_t camera = stream_view(world, &null, 5, PORTAL_TEST_SOUTH);
    bool loading = false;
    int32_t i;

    // Facing away from the bare opening: nothing loads
    for (i = 0; i < 10; i ++) {
        stream_frame(world);
    }

    test_int(stream_status(world, "streaming.annex").state, StreamingStateUnloaded);
    test_int(stream_status(world, "streaming.vault").state, StreamingStateUnloaded);

    // Facing it: the view sees the portal into the annex, which loads
    ecs_set(world, camera, Rotation, { 0, PORTAL_TEST_NORTH, 0 });
    for (i = 0; i < 20 &&
        stream_status(world, "streaming.annex").state != StreamingStateLoaded; i ++) {
        stream_frame(world);
        loading |= stream_status(world, "streaming.annex").state == StreamingStateLoading;
    }

    test_assert(loading);
    test_int(stream_status(world, "streaming.annex").state, StreamingStateLoaded);
    test_int(stream_status(world, "streaming.vault").state, StreamingStateUnloaded);
    test_int(stream_count(world, "streaming.annex.content"), 1);

    ecs_fini(world);
    box_render_null_free(null);
}

void PortalStream_sensor_loads_sector(void) {
    ecs_world_t *world = stream_world();
    ecs_entity_t opening = ecs_lookup(world, "streaming.hall_annex");
    ecs_entity_t actor = ecs_new(world);

    ecs_set(world, opening, PortalSensor, { .radius = 3 });
    ecs_add(world, actor, PortalActor);
    stream_walk(world, actor, 2, "streaming.hall");
    test_int(stream_status(world, "streaming.annex").state, StreamingStateUnloaded);

    // Near the opening: its sensor notices the actor and the annex loads
    stream_walk(world, actor, 8, "streaming.hall");
    test_assert(ecs_get(world, opening, PortalSensor)->near);
    stream_until_loaded(world, "streaming.annex");

    ecs_fini(world);
}

void PortalStream_unload_frees_draws(void) {
    ecs_world_t *world = stream_world();
    box_render_null_t *null;
    int32_t i, before, loaded;

    stream_view(world, &null, 5, PORTAL_TEST_SOUTH);
    stream_frame(world);
    stream_frame(world);
    before = stream_instances(null);

    stream_request(world, "streaming.vault", StreamingRequestLoad);
    for (i = 0; i < 20 &&
        stream_status(world, "streaming.vault").state != StreamingStateLoaded; i ++) {
        stream_frame(world);
    }

    stream_frame(world);
    loaded = stream_instances(null);
    test_assert(loaded >= before + 9);

    stream_request(world, "streaming.vault", StreamingRequestUnload);
    for (i = 0; i < 20; i ++) {
        stream_frame(world);
    }

    test_int(stream_status(world, "streaming.vault").state, StreamingStateUnloaded);
    test_int(stream_instances(null), before);

    ecs_fini(world);
    box_render_null_free(null);
}
