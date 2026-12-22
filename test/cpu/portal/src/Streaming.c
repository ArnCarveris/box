/**
 * @file Streaming.c
 * @brief box.streaming on its own: content that streams under an entity that is not a sector,
 * the status it goes through, the budget a frame, unloading, a missing prefab and the want hook.
 */

#include "portal_test.h"

/** A crate whose cargo is a prefab of four entities in three top-level children */
static const char *streaming_scene =
    "using box.streaming\n"
    "prefab Cargo {\n"
    "  a {}\n"
    "  b { b1 {} }\n"
    "  c {}\n"
    "}\n"
    "crate {}\n";

/** Create a world with the crate.
 *
 * @return The world
 */
static ecs_world_t* streaming_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_int(ecs_script_run(world, "streaming", streaming_scene, NULL), 0);

    return world;
}

/** Give the crate a source.
 *
 * @param world The world
 * @param prefab Path of the prefab, NULL for none
 * @param budget Entities a frame
 * @param request What to ask
 * @return The crate
 */
static ecs_entity_t streaming_source(
    ecs_world_t *world,
    const char *prefab,
    int32_t budget,
    StreamingRequest request)
{
    ecs_entity_t crate = ecs_lookup(world, "crate");

    test_assert(crate != 0);
    ecs_set(world, crate, StreamingSource, {
        .prefab = prefab ? ecs_lookup(world, prefab) : 0,
        .budget = budget,
        .request = request
    });

    return crate;
}

/** Get the state of the crate.
 *
 * @param world The world
 * @param crate The crate
 * @return Its state
 */
static StreamingState streaming_state(
    ecs_world_t *world,
    ecs_entity_t crate)
{
    const StreamingStatus *status = ecs_get(world, crate, StreamingStatus);

    test_assert(status != NULL);

    return status->state;
}

/** Count the children of the content of the crate.
 *
 * @param world The world
 * @param crate The crate
 * @return Its top-level instances, -1 without content
 */
static int32_t streaming_instances(
    ecs_world_t *world,
    ecs_entity_t crate)
{
    ecs_entity_t content = ecs_lookup_child(world, crate, "content");
    int32_t result = content ? 0 : -1;
    ecs_iter_t it = ecs_children(world, content);

    while (content && ecs_children_next(&it)) {
        result += it.count;
    }

    return result;
}

/** Run frames until the crate reaches a state.
 *
 * @param world The world
 * @param crate The crate
 * @param state The state
 * @return Frames run, -1 when it did not within 20
 */
static int32_t streaming_until(
    ecs_world_t *world,
    ecs_entity_t crate,
    StreamingState state)
{
    int32_t frames = 0;

    while (frames < 20 && streaming_state(world, crate) != state) {
        ecs_progress(world, 1.0f / 60.0f);
        frames ++;
    }

    return streaming_state(world, crate) == state ? frames : -1;
}

/** Want the crate every frame while asked to.
 *
 * @param world The world
 * @param ctx A bool, whether to want it
 */
static void streaming_want_crate(
    ecs_world_t *world,
    void *ctx)
{
    bool *want = ctx;

    if (*want) {
        box_streaming_want(world, ecs_lookup(world, "crate"));
    }
}

void Streaming_entity_loads_on_request(void)
{
    ecs_world_t *world = streaming_world();
    ecs_entity_t crate = streaming_source(world, "Cargo", 0, StreamingRequestLoad);

    test_int(streaming_state(world, crate), StreamingStateUnloaded);
    test_assert(streaming_until(world, crate, StreamingStateLoaded) > 0);
    test_int(streaming_instances(world, crate), 3);
    test_assert(ecs_lookup(world, "crate.content.b") != 0);
    test_assert(!ecs_has_id(world, crate, ecs_id(Sector)));

    ecs_fini(world);
}

void Streaming_budget_splits_frames(void)
{
    ecs_world_t *world = streaming_world();
    ecs_entity_t crate = streaming_source(world, "Cargo", 2, StreamingRequestLoad);

    ecs_progress(world, 1.0f / 60.0f);
    test_int(streaming_state(world, crate), StreamingStateLoading);
    test_int(streaming_instances(world, crate), 0);

    ecs_progress(world, 1.0f / 60.0f);
    test_int(streaming_instances(world, crate), 1);

    ecs_progress(world, 1.0f / 60.0f);
    test_int(streaming_instances(world, crate), 2);

    ecs_progress(world, 1.0f / 60.0f);
    test_int(streaming_instances(world, crate), 3);

    ecs_fini(world);
}

void Streaming_unload_deletes_content(void)
{
    ecs_world_t *world = streaming_world();
    ecs_entity_t crate = streaming_source(world, "Cargo", 0, StreamingRequestLoad);

    test_assert(streaming_until(world, crate, StreamingStateLoaded) > 0);
    streaming_source(world, "Cargo", 0, StreamingRequestUnload);
    test_assert(streaming_until(world, crate, StreamingStateUnloaded) > 0);
    test_int(streaming_instances(world, crate), -1);
    test_assert(ecs_is_alive(world, crate));

    ecs_fini(world);
}

void Streaming_missing_prefab_fails(void)
{
    ecs_world_t *world = streaming_world();
    ecs_entity_t crate = streaming_source(world, NULL, 0, StreamingRequestLoad);

    test_assert(streaming_until(world, crate, StreamingStateFailed) > 0);
    test_int(streaming_instances(world, crate), -1);

    ecs_fini(world);
}

void Streaming_auto_waits_for_want(void)
{
    ecs_world_t *world = streaming_world();
    ecs_entity_t crate = streaming_source(world, "Cargo", 0, StreamingRequestAuto);
    bool want = false;

    box_streaming_hook(world, streaming_want_crate, NULL, &want);
    test_int(streaming_until(world, crate, StreamingStateLoading), -1);

    want = true;
    test_assert(streaming_until(world, crate, StreamingStateLoaded) > 0);
    test_int(streaming_instances(world, crate), 3);

    ecs_fini(world);
}


void Streaming_release_unloads_when_unwanted(void)
{
    ecs_world_t *world = streaming_world();
    ecs_entity_t crate = streaming_source(world, "Cargo", 0, StreamingRequestAuto);
    bool want = true;

    box_streaming_hook(world, streaming_want_crate, NULL, &want);
    test_assert(streaming_until(world, crate, StreamingStateLoaded) > 0);

    // Something still wants it: it stays
    streaming_source(world, "Cargo", 0, StreamingRequestRelease);
    test_int(streaming_until(world, crate, StreamingStateUnloading), -1);
    test_int(streaming_state(world, crate), StreamingStateLoaded);

    // Nothing does: it goes at once, not after unload_after
    want = false;
    test_assert(streaming_until(world, crate, StreamingStateUnloaded) <= 2);
    test_int(streaming_instances(world, crate), -1);
    test_int(ecs_get(world, crate, StreamingSource)->request, StreamingRequestAuto);

    // It holds back no later want, and stays loaded for unload_after again
    want = true;
    test_assert(streaming_until(world, crate, StreamingStateLoaded) > 0);
    want = false;
    test_int(streaming_until(world, crate, StreamingStateUnloading), -1);

    ecs_fini(world);
}

/** Give the crate a file source.
 *
 * @param world The world
 * @param file The file
 * @return The crate
 */
static ecs_entity_t streaming_file(
    ecs_world_t *world,
    const char *file)
{
    ecs_entity_t crate = ecs_lookup(world, "crate");

    test_assert(crate != 0);
    ecs_set(world, crate, StreamingSource, {
        .file = ECS_CONST_CAST(char*, file),
        .request = StreamingRequestLoad
    });

    return crate;
}

/** Run frames until the crate reaches a state, waiting on its file read.
 *
 * @param world The world
 * @param crate The crate
 * @param state The state
 * @return Whether it did within 5 seconds
 */
static bool streaming_until_read(
    ecs_world_t *world,
    ecs_entity_t crate,
    StreamingState state)
{
    int32_t frames = 0;

    while (frames < 500 && streaming_state(world, crate) != state) {
        ecs_progress(world, 1.0f / 60.0f);
        ecs_os_sleep(0, 10 * 1000 * 1000);
        frames ++;
    }

    return streaming_state(world, crate) == state;
}

void Streaming_file_loads_content(void)
{
    ecs_world_t *world = streaming_world();
    ecs_entity_t crate = streaming_file(world, "test/assets/streaming/cargo.flecs");
    ecs_entity_t source;

    test_assert(streaming_until_read(world, crate, StreamingStateLoaded));
    test_int(streaming_instances(world, crate), 3);
    test_assert(ecs_lookup(world, "crate.content.b.b1") != 0);

    source = ecs_lookup(world, "crate.source");
    test_assert(source != 0);
    test_assert(ecs_has_id(world, source, EcsPrefab));
    test_assert(ecs_has_id(world, ecs_lookup(world, "crate.source.b.b1"), EcsPrefab));

    ecs_fini(world);
}

void Streaming_file_unload_and_reload(void)
{
    ecs_world_t *world = streaming_world();
    ecs_entity_t crate = streaming_file(world, "test/assets/streaming/cargo.flecs");

    test_assert(streaming_until_read(world, crate, StreamingStateLoaded));
    streaming_source(world, NULL, 0, StreamingRequestUnload);
    test_assert(streaming_until(world, crate, StreamingStateUnloaded) > 0);
    test_int(streaming_instances(world, crate), -1);
    test_assert(ecs_lookup(world, "crate.source") == 0);

    streaming_file(world, "test/assets/streaming/cargo.flecs");
    test_assert(streaming_until_read(world, crate, StreamingStateLoaded));
    test_int(streaming_instances(world, crate), 3);

    ecs_fini(world);
}

void Streaming_release_while_reading(void)
{
    const char *file = "test/assets/streaming/cargo.flecs";
    ecs_world_t *world = streaming_world();
    ecs_entity_t crate = streaming_file(world, file);

    // Released before the file is read: the late read makes no content
    ecs_progress(world, 1.0f / 60.0f);
    test_int(streaming_state(world, crate), StreamingStateLoading);
    ecs_set(world, crate, StreamingSource, {
        .file = ECS_CONST_CAST(char*, file),
        .request = StreamingRequestRelease
    });
    test_assert(streaming_until(world, crate, StreamingStateUnloaded) > 0);
    test_assert(!streaming_until_read(world, crate, StreamingStateLoading));
    test_assert(ecs_lookup(world, "crate.source") == 0);
    test_int(ecs_get(world, crate, StreamingSource)->request, StreamingRequestAuto);
    test_assert(ecs_get(world, crate, StreamingSource)->file != NULL);

    // Released and loaded again at once, with the first read still on its way
    streaming_file(world, file);
    ecs_progress(world, 1.0f / 60.0f);
    ecs_set(world, crate, StreamingSource, {
        .file = ECS_CONST_CAST(char*, file),
        .request = StreamingRequestRelease
    });
    ecs_progress(world, 1.0f / 60.0f);
    ecs_progress(world, 1.0f / 60.0f);
    streaming_file(world, file);
    test_assert(streaming_until_read(world, crate, StreamingStateLoaded));
    test_int(streaming_instances(world, crate), 3);

    ecs_fini(world);
}

/** Content with an Array whose prototype has a part of its own, as deep in the content as the racks
 * of a ship are */
static const char *streaming_array_scene =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.material\n"
    "using box.spatial\n"
    "prefab Dark { Rgb: {39, 54, 65} }\n"
    "prefab Light { Rgb: {120, 142, 154} }\n"
    "template Shelf {\n"
    "  prop count: i32 = 4\n"
    "  row {\n"
    "    Array: {axis: X, count: count, spacing: 1}\n"
    "    cell : Dark {\n"
    "      Position: {0, 0, 0}; Box: {0.5, 0.5, 0.5}\n"
    "      cap : Light { Position: {0, 0.4, 0}; Box: {0.2, 0.2, 0.2} }\n"
    "    }\n"
    "  }\n"
    "}\n"
    "prefab Rack { hold { bay { wall { rack { shelf { Shelf: {} } } } } } }\n";

/** Count the children of the instances of all arrays.
 *
 * @param world The world
 * @return Number of children
 */
static int32_t streaming_array_parts(
    ecs_world_t *world)
{
    int32_t i, count = 0;
    ecs_entity_t instances[16];
    test_assert(ecs_count(world, ArrayInstance) <= 16);

    ecs_iter_t it = ecs_each(world, ArrayInstance);
    while (ecs_each_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            instances[count ++] = it.entities[i];
        }
    }

    int32_t result = 0;
    for (i = 0; i < count; i ++) {
        ecs_iter_t children = ecs_children(world, instances[i]);
        while (ecs_children_next(&children)) {
            result += children.count;
        }
    }

    return result;
}

void Streaming_array_content_unloads(void)
{
    ecs_world_t *world = streaming_world();
    int32_t i;

    test_int(ecs_script_run(world, "streaming_array", streaming_array_scene, NULL), 0);

    // Twice: the second load instantiates the prefab again after its content is gone
    for (i = 0; i < 2; i ++) {
        ecs_entity_t crate = streaming_source(world, "Rack", 0, StreamingRequestLoad);
        test_assert(streaming_until(world, crate, StreamingStateLoaded) > 0);
        test_int(ecs_count(world, ArrayInstance), 4);

        // One cap per cell, not one more made by the prefab
        test_int(streaming_array_parts(world), 4);

        streaming_source(world, "Rack", 0, StreamingRequestUnload);
        test_assert(streaming_until(world, crate, StreamingStateUnloaded) > 0);
        test_assert(ecs_lookup(world, "crate.content") == 0);
        test_int(ecs_count(world, ArrayInstance), 0);
    }

    ecs_fini(world);
}

void Streaming_missing_file_fails(void)
{
    ecs_world_t *world = streaming_world();
    ecs_entity_t crate;
    int32_t level = ecs_log_set_level(-1);

    crate = streaming_file(world, "test/assets/streaming/none.flecs");
    test_assert(streaming_until_read(world, crate, StreamingStateFailed));
    test_int(streaming_instances(world, crate), -1);

    ecs_log_set_level(level);
    ecs_fini(world);
}

void Streaming_broken_file_fails(void)
{
    ecs_world_t *world = streaming_world();
    ecs_entity_t crate;
    int32_t level = ecs_log_set_level(-1);

    crate = streaming_file(world, "test/assets/streaming/broken.flecs");
    test_assert(streaming_until_read(world, crate, StreamingStateFailed));
    test_int(streaming_instances(world, crate), -1);
    test_assert(ecs_lookup(world, "crate.source") == 0);

    ecs_log_set_level(level);
    ecs_fini(world);
}

/** Give an entity a file source with a context, which a worker world builds.
 *
 * @param world The world
 * @param e The entity
 * @param file The file
 */
static void streaming_context(
    ecs_world_t *world,
    ecs_entity_t e,
    const char *file)
{
    ecs_set(world, e, StreamingSource, {
        .file = ECS_CONST_CAST(char*, file),
        .context = ECS_CONST_CAST(char*, "test/assets/streaming/parts.flecs"),
        .request = StreamingRequestLoad
    });
}

/** Create a world with the crate and the context of the worker's content.
 *
 * @return The world
 */
static ecs_world_t* streaming_context_world(void)
{
    ecs_world_t *world = streaming_world();

    test_int(ecs_script_run_file(world, "test/assets/streaming/parts.flecs"), 0);

    return world;
}

void Streaming_context_copies_content(void)
{
    ecs_world_t *world = streaming_context_world();
    ecs_entity_t crate = ecs_lookup(world, "crate");
    ecs_entity_t post;
    WorldTransform buf;
    const WorldTransform *t;

    streaming_context(world, crate, "test/assets/streaming/shelves.flecs");
    test_assert(streaming_until_read(world, crate, StreamingStateLoaded));
    test_int(streaming_instances(world, crate), 2);

    // The parts of a template, with their pose, size and the material of the main world
    post = ecs_lookup(world, "crate.content.right.post");
    test_assert(post != 0);
    test_flt(ecs_get(world, post, Box)->y, 3);
    test_assert(ecs_has_pair(world, post, EcsIsA, ecs_lookup(world, "ShelfPaint")));
    t = box_transform_world(world, post, &buf);
    test_assert(t != NULL);
    test_assert(fabs(t->position[0] - 5) < 1e-3);
    test_assert(fabs(t->position[1] - 1.5) < 1e-3);
    test_assert(ecs_lookup(world, "crate.source") == 0);

    streaming_source(world, NULL, 0, StreamingRequestUnload);
    test_assert(streaming_until(world, crate, StreamingStateUnloaded) > 0);
    test_int(streaming_instances(world, crate), -1);

    streaming_context(world, crate, "test/assets/streaming/shelves.flecs");
    test_assert(streaming_until_read(world, crate, StreamingStateLoaded));
    test_int(streaming_instances(world, crate), 2);

    ecs_fini(world);
}

void Streaming_context_builds_in_turn(void)
{
    ecs_world_t *world = streaming_context_world();
    ecs_entity_t crate = ecs_lookup(world, "crate");
    ecs_entity_t other = ecs_entity(world, { .name = "other" });

    streaming_context(world, crate, "test/assets/streaming/shelves.flecs");
    streaming_context(world, other, "test/assets/streaming/cargo.flecs");
    test_assert(streaming_until_read(world, other, StreamingStateLoaded));
    test_int(streaming_state(world, crate), StreamingStateLoaded);
    test_int(streaming_instances(world, crate), 2);
    test_int(streaming_instances(world, other), 3);

    ecs_fini(world);
}

void Streaming_context_broken_file_fails(void)
{
    ecs_world_t *world = streaming_context_world();
    ecs_entity_t crate = ecs_lookup(world, "crate");
    int32_t level = ecs_log_set_level(-1);

    streaming_context(world, crate, "test/assets/streaming/broken.flecs");
    test_assert(streaming_until_read(world, crate, StreamingStateFailed));

    // The worker goes on with the next content
    streaming_source(world, NULL, 0, StreamingRequestUnload);
    streaming_context(world, ecs_entity(world, { .name = "other" }),
        "test/assets/streaming/shelves.flecs");
    test_assert(streaming_until_read(world, ecs_lookup(world, "other"), StreamingStateLoaded));

    ecs_log_set_level(level);
    ecs_fini(world);
}

/** Count what is under an entity.
 *
 * @param world The world
 * @param e The entity, 0 for none
 * @return Its descendants
 */
static int32_t streaming_parts(
    ecs_world_t *world,
    ecs_entity_t e)
{
    int32_t i, result = 0;

    if (e) {
        ecs_iter_t it = ecs_children(world, e);

        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                result += 1 + streaming_parts(world, it.entities[i]);
            }
        }
    }

    return result;
}

/** Give the crate the yard, too much to delete in a frame.
 *
 * @param world The world
 * @param context Whether the worker world builds it
 * @param request What to ask
 * @return The crate
 */
static ecs_entity_t streaming_yard(
    ecs_world_t *world,
    bool context,
    StreamingRequest request)
{
    ecs_entity_t crate = ecs_lookup(world, "crate");

    ecs_set(world, crate, StreamingSource, {
        .file = "test/assets/streaming/yard.flecs",
        .context = context ? "test/assets/streaming/parts.flecs" : NULL,
        .request = request
    });

    return crate;
}

/** Get where the row of the yard ends.
 *
 * @param world The world
 * @return Largest x of its cells in world space
 */
static double streaming_row_end(
    ecs_world_t *world)
{
    ecs_iter_t it = ecs_children(world, ecs_lookup(world, "crate.content.row"));
    double result = 0;
    int32_t i;

    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            WorldTransform buf;
            const WorldTransform *t = box_transform_world(world, it.entities[i], &buf);

            result = t && t->position[0] > result ? t->position[0] : result;
        }
    }

    return result;
}

/** Run frames until the crate is unloaded: it is Unloading while any of its content is left, and
 * none of it comes back.
 *
 * @param world The world
 * @param crate The crate, Loading or Loaded
 * @return Frames in which content was left
 */
static int32_t streaming_unload_frames(
    ecs_world_t *world,
    ecs_entity_t crate)
{
    int32_t frames = 0, left = INT32_MAX;

    ecs_progress(world, 1.0f / 60.0f);

    while (frames < 2000 && streaming_state(world, crate) == StreamingStateUnloading) {
        int32_t parts = streaming_parts(world, ecs_lookup(world, "crate.content")) +
            streaming_parts(world, ecs_lookup(world, "crate.source"));

        test_assert(parts <= left);
        left = parts;
        frames ++;
        ecs_progress(world, 1.0f / 60.0f);
    }

    test_int(streaming_state(world, crate), StreamingStateUnloaded);
    test_assert(ecs_lookup(world, "crate.content") == 0);
    test_assert(ecs_lookup(world, "crate.source") == 0);

    return frames;
}

void Streaming_unload_spreads_frames(void)
{
    ecs_world_t *world = streaming_context_world();
    ecs_entity_t crate = streaming_yard(world, false, StreamingRequestLoad);
    int32_t cells, pegs, frames = 0;
    double end;

    test_assert(streaming_until_read(world, crate, StreamingStateLoaded));
    end = streaming_row_end(world);
    test_assert(end > 100);
    cells = ecs_count(world, ArrayInstance);
    pegs = streaming_parts(world, ecs_lookup(world, "crate.content.rack"));
    test_int(cells, 400);
    test_int(pegs, 400);

    // What an Array or a template made goes in one frame, as they make a part that is gone again
    streaming_yard(world, false, StreamingRequestUnload);

    while (frames < 2000 && streaming_state(world, crate) != StreamingStateUnloaded) {
        int32_t cells_left, pegs_left;

        ecs_progress(world, 1.0f / 60.0f);
        cells_left = ecs_count(world, ArrayInstance);
        pegs_left = streaming_parts(world, ecs_lookup(world, "crate.content.rack"));
        test_assert(cells_left == cells || !cells_left);
        test_assert(pegs_left == pegs || !pegs_left);
        frames ++;
    }

    test_assert(frames > 2);
    test_int(streaming_state(world, crate), StreamingStateUnloaded);

    // Copies of a worker world have neither: the cells are where the Array put them, without it
    streaming_yard(world, true, StreamingRequestLoad);
    test_assert(streaming_until_read(world, crate, StreamingStateLoaded));
    test_int(ecs_count(world, Array), 0);
    test_int(ecs_count(world, ArrayInstance), 0);
    test_assert(fabs(streaming_row_end(world) - end) < 1e-3);
    streaming_yard(world, true, StreamingRequestUnload);
    test_assert(streaming_unload_frames(world, crate) > 1);

    ecs_fini(world);
}

void Streaming_unload_wanted_again(void)
{
    ecs_world_t *world = streaming_context_world();
    ecs_entity_t crate = streaming_yard(world, false, StreamingRequestAuto);
    bool want = true;
    int32_t parts;

    box_streaming_hook(world, streaming_want_crate, NULL, &want);
    test_assert(streaming_until_read(world, crate, StreamingStateLoaded));
    parts = streaming_parts(world, ecs_lookup(world, "crate.content"));

    want = false;
    streaming_yard(world, false, StreamingRequestRelease);
    test_assert(streaming_until(world, crate, StreamingStateUnloading) > 0);
    ecs_progress(world, 1.0f / 60.0f);
    test_int(streaming_state(world, crate), StreamingStateUnloading);
    test_int(ecs_get(world, crate, StreamingSource)->request, StreamingRequestRelease);

    // It unloads whole first, then loads as before
    want = true;
    streaming_unload_frames(world, crate);
    test_int(ecs_get(world, crate, StreamingSource)->request, StreamingRequestAuto);
    test_assert(streaming_until_read(world, crate, StreamingStateLoaded));
    test_int(streaming_parts(world, ecs_lookup(world, "crate.content")), parts);

    ecs_fini(world);
}

void Streaming_unload_while_copying(void)
{
    ecs_world_t *world = streaming_context_world();
    ecs_entity_t crate = streaming_yard(world, true, StreamingRequestLoad);
    int32_t i, parts;

    for (i = 0; i < 500 && ecs_get(world, crate, StreamingStatus)->progress <= 0; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        ecs_os_sleep(0, 10 * 1000 * 1000);
    }

    test_int(streaming_state(world, crate), StreamingStateLoading);
    test_assert(ecs_get(world, crate, StreamingStatus)->progress < 0.9f);

    // The worker stops copying, or what it adds would keep the content from going
    streaming_yard(world, true, StreamingRequestUnload);
    streaming_unload_frames(world, crate);

    streaming_yard(world, true, StreamingRequestLoad);
    test_assert(streaming_until_read(world, crate, StreamingStateLoaded));
    parts = streaming_parts(world, ecs_lookup(world, "crate.content"));

    // The rack, the row, the stacks and their parts
    test_int(parts, 401 + 401 + 60 * 31);

    ecs_fini(world);
}

void Streaming_quit_while_unloading(void)
{
    ecs_world_t *world = streaming_context_world();
    ecs_entity_t crate = streaming_yard(world, false, StreamingRequestLoad);

    test_assert(streaming_until_read(world, crate, StreamingStateLoaded));
    streaming_yard(world, false, StreamingRequestUnload);
    ecs_progress(world, 1.0f / 60.0f);
    ecs_progress(world, 1.0f / 60.0f);
    test_int(streaming_state(world, crate), StreamingStateUnloading);

    ecs_fini(world);
}
