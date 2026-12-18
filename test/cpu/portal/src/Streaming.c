/**
 * @file Streaming.c
 * @brief box.streaming on its own: content that streams under an entity that is not a space,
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
    test_assert(!ecs_has_id(world, crate, ecs_id(VisSpace)));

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
