/**
 * @file render/pcg.c
 * @brief Extract of the GPU placement of pcg.Area entities: the batches the areas queued go into
 * the packet, and the results the backend read back go back to the areas.
 */

#include "render.h"
#include "packet_terrain.h"
#include "render_backend.h"
#include "../texture/texture.h"
#include "../pcg/place.h"

/** What the extract keeps between frames */
typedef struct box_render_pcg_t {
    ecs_vec_t batches;          /**< box_pcg_batch_t taken from the areas */
    ecs_vec_t results;          /**< box_render_pcg_result_t taken from the backend */
    ecs_vec_t delivered;        /**< box_pcg_result_t handed to the areas */
} box_render_pcg_t;

/** Append a batch to the packet.
 *
 * @param world The world
 * @param p The packet
 * @param b The batch
 */
static void box_render_pcg_batch(
    const ecs_world_t *world,
    box_render_packet_t *p,
    const box_pcg_batch_t *b)
{
    const box_textures_t *textures = box_textures_get(world);
    const ecs_entity_t *anchors = ecs_vec_first_t(&b->anchors, ecs_entity_t);
    uint32_t i, anchor_count = (uint32_t)ecs_vec_count(&b->anchors);
    box_render_pcg_batch_t *out = box_render_packet_append_t(p, pcg_batches,
        box_render_pcg_batch_t);
    uint32_t words = (uint32_t)ecs_vec_count(&b->inputs);
    uint32_t passes = (uint32_t)ecs_vec_count(&b->passes);
    *out = (box_render_pcg_batch_t){ .serial = b->serial, .terrain = b->terrain,
        .input_words = words, .pass_count = passes / BOX_PCG_PASS_WORDS, .jobs = b->jobs,
        .entry_words = b->entry_words, .record_words = b->record_words,
        .anchor_count = anchor_count };
    void *in = box_render_packet_reserve(p, words * (uint32_t)sizeof(uint32_t), &out->inputs);
    if (in) {
        ecs_os_memcpy_n(in, ecs_vec_first(&b->inputs), uint32_t, (int32_t)words);
    }

    void *pass = box_render_packet_reserve(p, passes * (uint32_t)sizeof(uint32_t), &out->passes);
    if (pass) {
        ecs_os_memcpy_n(pass, ecs_vec_first(&b->passes), uint32_t, (int32_t)passes);
    }

    uint32_t *handles = anchor_count ? box_render_packet_reserve(p,
        anchor_count * (uint32_t)sizeof(uint32_t), &out->anchors) : NULL;
    for (i = 0; handles && i < anchor_count; i ++) {
        handles[i] = box_textures_handle(textures, anchors[i]);
    }
}

/** Hand the results of the backend to the areas and move the batches of the areas into the
 * packet, while the world renders with the GPU backend.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractPcg(
    ecs_iter_t *it)
{
    box_render_pcg_t *s = it->ctx;
    ecs_world_t *world = it->world;
    int32_t i;
    if (!box_render_gpu_pcg_results(world, &s->results)) {
        goto done;
    }

    const box_render_pcg_result_t *r = ecs_vec_first_t(&s->results, box_render_pcg_result_t);
    ecs_vec_clear(&s->delivered);
    for (i = 0; i < ecs_vec_count(&s->results); i ++) {
        *ecs_vec_append_t(NULL, &s->delivered, box_pcg_result_t) = (box_pcg_result_t){
            .serial = r[i].serial, .words = r[i].words, .count = r[i].count };
    }

    box_pcg_place_deliver(world, ecs_vec_first(&s->delivered), ecs_vec_count(&s->delivered));
    ecs_vec_clear(&s->results);
    box_pcg_place_take(world, &s->batches);
    box_render_packet_t *p = ecs_vec_count(&s->batches) ? box_render_packet(world) : NULL;
    for (i = 0; i < ecs_vec_count(&s->batches); i ++) {
        box_pcg_batch_t *b = ecs_vec_get_t(&s->batches, box_pcg_batch_t, i);
        if (p) {
            box_render_pcg_batch(world, p, b);
        }

        box_pcg_batch_fini(b);
    }

    if (p) {
        box_render_packet_use(p, BOX_RENDER_SHADER_PCG_PLACE);
    }

    ecs_vec_clear(&s->batches);
done:
    return;
}

/** Free the state of the extract.
 *
 * @param ptr The state
 */
static void box_render_pcg_free(
    void *ptr)
{
    box_render_pcg_t *s = ptr;
    box_render_pcg_result_t *r = ecs_vec_first_t(&s->results, box_render_pcg_result_t);
    int32_t i;
    for (i = 0; i < ecs_vec_count(&s->results); i ++) {
        ecs_os_free(r[i].words);
    }

    ecs_vec_fini_t(NULL, &s->batches, box_pcg_batch_t);
    ecs_vec_fini_t(NULL, &s->results, box_render_pcg_result_t);
    ecs_vec_fini_t(NULL, &s->delivered, box_pcg_result_t);
    ecs_os_free(s);
}

/** Check whether a world renders with the GPU backend, which runs the batches of placement.
 *
 * @param world The world
 * @return Whether it does
 */
static bool box_render_pcg_backend(
    const ecs_world_t *world)
{
    box_render_gpu_device_t device;

    return box_render_gpu_device(ECS_CONST_CAST(ecs_world_t*, world), &device) &&
        !device.failed;
}

void box_render_pcg_init(
    ecs_world_t *world)
{
    box_render_pcg_t *s = ecs_os_calloc_t(box_render_pcg_t);
    ecs_vec_init_t(NULL, &s->batches, box_pcg_batch_t, 0);
    ecs_vec_init_t(NULL, &s->results, box_render_pcg_result_t, 0);
    ecs_vec_init_t(NULL, &s->delivered, box_pcg_result_t, 0);
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.Pcg" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractPcg,
        .ctx = s,
        .ctx_free = box_render_pcg_free
    });
    box_pcg_place_backend(box_render_pcg_backend);
}
