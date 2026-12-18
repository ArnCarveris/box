/**
 * @file PcgProgram.c
 * @brief Tests for the placement program a pcg.Area compiles to for the GPU (src/pcg/program.c):
 * the words of its nodes, the seeds of its roots, nested clusters and their reach, choices, the
 * classes of its places by the radius of their kinds and lowered by what they read, strata,
 * thinned groups and margins, and areas the GPU cannot run. No GPU runs the programs here.
 *
 * The rules are those of test/assets/pcg/rules.flecs.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "terrain.h"
#include "place.h"

void PcgProgram_rule_dependencies(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    PcgArea area = {.rule = ecs_lookup(world, "Grove")};
    box_pcg_program_t p;
    box_pcg_compile(world, &area, &p);
    ecs_map_t changed;
    ecs_map_init(&changed, NULL);
    ecs_map_ensure(&changed, ecs_lookup(world, "Forest"));
    test_bool(box_pcg_program_changed(&p, &changed), false);
    const char *sources[] = {"Grove", "GroveSet", "GroveBush.bush", "PcgTree", "PcgRock"};
    for (int i = 0; i < 5; i ++) {
        ecs_entity_t e = ecs_lookup(world, sources[i]);
        test_assert(e != 0);
        ecs_map_ensure(&changed, e);
        test_bool(box_pcg_program_changed(&p, &changed), true);
        ecs_map_remove(&changed, e);
    }
    ecs_map_fini(&changed);
    box_pcg_program_fini(&p);
    ecs_fini(world);
}

/** Create a world with the rules, a flat terrain and an area of a rule on it, evaluated once.
 *
 * @param rule Name of the rule
 * @param area Receives the area
 * @param out Receives the program of the area
 * @return The world
 */
static ecs_world_t* pp_world(
    const char *rule,
    ecs_entity_t *area,
    box_pcg_gpu_t *out)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/pcg/rules.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t node = ecs_new(world);
    ecs_set(world, node, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_entity(world, { .name = "pp_land" });
    ecs_set(world, terrain, Terrain, {.height = node, .tile_size = 32, .resolution = 17,
        .levels = 3, .lod_distance = 96, .budget = 4});
    *area = ecs_new(world);
    ecs_set(world, *area, Position, {0, 0, 0});
    ecs_set(world, *area, Rectangle, {{64, 64}});
    ecs_set(world, *area, PcgArea, {.rule = ecs_lookup(world, rule), .seed = 3,
        .ground = terrain, .chunk = 64});
    ecs_progress(world, 0);
    box_pcg_gpu_init(out);
    test_bool(box_pcg_area_gpu_compile(world, *area, out), true);

    return world;
}

/** Find the node of a place of a prefab.
 *
 * @param world The world
 * @param p The program
 * @param prefab Name of the prefab
 * @return The node, -1 for none
 */
static int32_t pp_place(
    ecs_world_t *world,
    const box_pcg_gpu_t *p,
    const char *prefab)
{
    ecs_entity_t e = ecs_lookup(world, prefab);
    const box_pcg_item_t *items = ecs_vec_first_t(&p->items, box_pcg_item_t);
    int32_t i, result = -1;
    test_assert(e != 0);
    for (i = 0; i < ecs_vec_count(&p->items) && result < 0; i ++) {
        if (items[i].prefab == e) {
            result = items[i].node;
        }
    }

    return result;
}

/** Get a float of a word.
 *
 * @param u The word
 * @return The float
 */
static float pp_float(
    uint32_t u)
{
    float result;
    ecs_os_memcpy(&result, &u, ECS_SIZEOF(float));

    return result;
}

void PcgProgram_scatter_words(void) {
    ecs_entity_t area;
    box_pcg_gpu_t p;
    ecs_world_t *world = pp_world("PlTrees", &area, &p);
    test_bool(p.valid, true);
    test_int(ecs_vec_count(&p.roots), 1);
    const box_pcg_root_t *root = ecs_vec_first_t(&p.roots, box_pcg_root_t);
    const uint32_t *n = box_pcg_gpu_node(&p, root->node);
    test_assert(n != NULL);
    test_uint(n[BOX_PCG_N_OP], BOX_PCG_OP_SCATTER);
    test_assert(n[BOX_PCG_N_FLAGS] & BOX_PCG_NODE_POISSON);
    int32_t lattice = (int32_t)lround(4.0 / sqrt(2.0) * BOX_PCG_FIXED);
    test_int((int32_t)n[BOX_PCG_N_ARGS], lattice);
    test_int(root->lattice, lattice);
    test_int(root->jitter, lattice);
    test_int(root->margin, 0);
    test_flt(pp_float(n[BOX_PCG_N_ARGS + 4]), 4096.0f * 4096.0f);
    const PcgArea *config = ecs_get(world, area, PcgArea);
    test_int(config->seed, 3);
    test_uint(box_pcg_gpu_header(&p, BOX_PCG_H_REGION), 1);
    test_uint(box_pcg_gpu_header(&p, BOX_PCG_H_NODE_COUNT), 2 + 2);
    test_assert(p.hash != 0);
    box_pcg_gpu_fini(&p);
    ecs_fini(world);
}

void PcgProgram_root_seed(void) {
    ecs_entity_t a, b;
    box_pcg_gpu_t pa, pb;
    ecs_world_t *wa = pp_world("PlTrees", &a, &pa);
    ecs_world_t *wb = pp_world("PlTrees", &b, &pb);
    test_uint(pa.hash, pb.hash);
    PcgArea *config = ecs_get_mut(wb, b, PcgArea);
    config->seed = 4;
    ecs_modified(wb, b, PcgArea);
    ecs_progress(wb, 0);
    test_bool(box_pcg_area_gpu_compile(wb, b, &pb), true);
    test_assert(pa.hash != pb.hash);
    const box_pcg_root_t *ra = ecs_vec_first_t(&pa.roots, box_pcg_root_t);
    const box_pcg_root_t *rb = ecs_vec_first_t(&pb.roots, box_pcg_root_t);
    test_assert(box_pcg_gpu_node(&pa, ra->node)[BOX_PCG_N_ARGS + 5] !=
        box_pcg_gpu_node(&pb, rb->node)[BOX_PCG_N_ARGS + 5]);
    box_pcg_gpu_fini(&pa);
    box_pcg_gpu_fini(&pb);
    ecs_fini(wa);
    ecs_fini(wb);
}

void PcgProgram_choice_options(void) {
    ecs_entity_t area;
    box_pcg_gpu_t p;
    ecs_world_t *world = pp_world("PlTrees", &area, &p);
    int32_t oak = pp_place(world, &p, "PlOak"), pine = pp_place(world, &p, "PlPine");
    test_assert(oak >= 0 && pine >= 0 && oak != pine);
    const uint32_t *n = box_pcg_gpu_node(&p, oak);
    test_uint(n[BOX_PCG_N_OP], BOX_PCG_OP_PLACE);
    test_flt(pp_float(n[BOX_PCG_N_ARGS + 4]), 360.0f);
    const uint32_t *words = ecs_vec_first_t(&p.words, uint32_t);
    int32_t i, choice = -1;
    for (i = 0; i < (int32_t)box_pcg_gpu_header(&p, BOX_PCG_H_NODE_COUNT); i ++) {
        if (box_pcg_gpu_node(&p, i)[BOX_PCG_N_OP] == BOX_PCG_OP_CHOICE) {
            choice = i;
        }
    }

    test_assert(choice >= 0);
    const uint32_t *c = box_pcg_gpu_node(&p, choice);
    test_uint(c[BOX_PCG_N_ARGS + 1], 2);
    test_flt(pp_float(c[BOX_PCG_N_ARGS + 2]), 3.0f);
    const uint32_t *o = &words[box_pcg_gpu_header(&p, BOX_PCG_H_OPTIONS) +
        c[BOX_PCG_N_ARGS] * BOX_PCG_OPTION_WORDS];
    test_flt(pp_float(o[0]), 2.0f);
    test_uint(o[1], BOX_PCG_EMIT_NODE);
    test_uint(o[2], (uint32_t)oak);
    test_uint(o[BOX_PCG_OPTION_WORDS + 2], (uint32_t)pine);
    box_pcg_gpu_fini(&p);
    ecs_fini(world);
}

void PcgProgram_nested_clusters(void) {
    ecs_entity_t area;
    box_pcg_gpu_t p;
    ecs_world_t *world = pp_world("PlGroves", &area, &p);
    test_bool(p.valid, true);
    int32_t oak = pp_place(world, &p, "PlOak"), fern = pp_place(world, &p, "PlFern");
    const uint32_t *no = box_pcg_gpu_node(&p, oak), *nf = box_pcg_gpu_node(&p, fern);
    test_uint(no[BOX_PCG_N_CLASS], 2);
    test_uint(nf[BOX_PCG_N_CLASS], 0);
    test_flt((float)p.reach[2], 8.0f);
    test_flt((float)p.reach[0], 11.0f);
    test_uint(p.classes, (1u << 0) | (1u << 2));
    const box_pcg_root_t *root = ecs_vec_first_t(&p.roots, box_pcg_root_t);
    uint32_t mask = box_pcg_gpu_node(&p, root->node)[BOX_PCG_N_MASK];
    test_assert(mask & BOX_PCG_MASK_BIT(2, 0));
    test_assert(mask & BOX_PCG_MASK_BIT(0, 0));
    box_pcg_gpu_fini(&p);
    ecs_fini(world);
}

void PcgProgram_strata_and_imports(void) {
    ecs_entity_t area;
    box_pcg_gpu_t p;
    ecs_world_t *world = pp_world("PlLayered", &area, &p);
    test_bool(p.valid, true);
    int32_t oak = pp_place(world, &p, "PlOak"), bush = pp_place(world, &p, "PlBush");
    int32_t fern = pp_place(world, &p, "PlFern");
    const uint32_t *no = box_pcg_gpu_node(&p, oak), *nb = box_pcg_gpu_node(&p, bush);
    const uint32_t *nf = box_pcg_gpu_node(&p, fern);
    test_uint(no[BOX_PCG_N_CLASS], 2);
    test_uint(nb[BOX_PCG_N_CLASS], 1);
    test_uint(nf[BOX_PCG_N_CLASS], 0);
    test_assert(nb[BOX_PCG_N_STRATUM] > no[BOX_PCG_N_STRATUM]);
    test_assert(nf[BOX_PCG_N_STRATUM] > nb[BOX_PCG_N_STRATUM]);
    test_assert(nf[BOX_PCG_N_GROUP] != 0);
    test_assert(p.grouped & (1u << nf[BOX_PCG_N_STRATUM]));
    test_assert(p.reads[1] != 0);
    test_assert(p.reads[0] != 0);
    test_uint(p.reads[2], 0);
    test_flt((float)p.group_reach, 1.3f);
    test_flt((float)p.read_reach, 5.8f);
    test_int(p.demoted, 0);
    box_pcg_gpu_fini(&p);
    ecs_fini(world);
}

void PcgProgram_group_scatter_mask(void) {
    ecs_entity_t area;
    box_pcg_gpu_t p;
    ecs_world_t *world = pp_world("PlLayered", &area, &p);
    test_bool(p.valid, true);
    int32_t fern = pp_place(world, &p, "PlFern");
    const uint32_t *producer = box_pcg_gpu_node(&p, fern);
    uint64_t bit = BOX_PCG_MASK_BIT(producer[BOX_PCG_N_CLASS], producer[BOX_PCG_N_STRATUM]);
    int grouped = 0;
    test_int(ecs_vec_count(&p.roots), 3);
    for (int i = 0; i < ecs_vec_count(&p.roots); i ++) {
        const box_pcg_root_t *root = ecs_vec_get_t(&p.roots, box_pcg_root_t, i);
        const uint32_t *n = box_pcg_gpu_node(&p, root->node);
        uint64_t pre = n[BOX_PCG_N_PRE_MASK] | ((uint64_t)n[BOX_PCG_N_PRE_MASK_HI] << 32);
        test_uint(pre, box_pcg_gpu_mask(n) & bit);
        grouped += pre != 0;
    }
    test_int(grouped, 1);
    box_pcg_gpu_fini(&p);
    ecs_fini(world);
}

void PcgProgram_scatter_reach(void) {
    ecs_entity_t area;
    box_pcg_gpu_t p;
    ecs_world_t *world = pp_world("PlGroves", &area, &p);
    box_pcg_gpu_fini(&p);
    test_int(ecs_script_run(world, "small",
        "using box.world\n"
        "PlGroves { local { pcg.Scatter: {spacing: 2, density: 1, emit: PlFern} } }", NULL), 0);
    ecs_progress(world, 0);
    box_pcg_gpu_init(&p);
    test_assert(box_pcg_area_gpu_compile(world, area, &p));
    test_int(ecs_vec_count(&p.roots), 2);
    int nested = 0;
    for (int i = 0; i < 2; i ++) {
        const box_pcg_root_t *r = ecs_vec_get_t(&p.roots, box_pcg_root_t, i);
        if (r->reach[2][0]) {
            test_flt(r->reach[2][0], 8);
            test_flt(r->reach[0][0], 11);
            nested ++;
        } else {
            test_flt(r->reach[0][0], 0);
        }
    }
    test_int(nested, 1);
    box_pcg_gpu_fini(&p);
    ecs_fini(world);
}

void PcgProgram_finer_reader_demoted(void) {
    ecs_entity_t area;
    box_pcg_gpu_t p;
    ecs_world_t *world = pp_world("PlDemote", &area, &p);
    test_bool(p.valid, true);
    int32_t oak = pp_place(world, &p, "PlOak"), fern = pp_place(world, &p, "PlFern");
    test_uint(box_pcg_gpu_node(&p, oak)[BOX_PCG_N_CLASS], 0);
    test_uint(box_pcg_gpu_node(&p, fern)[BOX_PCG_N_CLASS], 0);
    test_int(p.demoted, 1);
    test_assert(p.need[0][box_pcg_gpu_node(&p, fern)[BOX_PCG_N_STRATUM]] > 2.0);
    box_pcg_gpu_fini(&p);
    ecs_fini(world);
}

void PcgProgram_unsupported(void) {
    ecs_entity_t area;
    box_pcg_gpu_t p;
    ecs_world_t *world = pp_world("PlEdge", &area, &p);
    test_bool(p.valid, false);
    box_pcg_gpu_fini(&p);
    ecs_fini(world);
}

void PcgProgram_conditions(void) {
    ecs_entity_t area;
    box_pcg_gpu_t p;
    ecs_world_t *world = pp_world("PlFiltered", &area, &p);
    test_bool(p.valid, true);
    int32_t flower = pp_place(world, &p, "PlFlower");
    test_assert(flower >= 0);
    const uint32_t *words = ecs_vec_first_t(&p.words, uint32_t);
    const box_pcg_root_t *roots = ecs_vec_first_t(&p.roots, box_pcg_root_t);
    const uint32_t *n = box_pcg_gpu_node(&p, roots[0].node);
    test_assert(n[BOX_PCG_N_WHEN] != 0);
    const uint32_t *w = &words[box_pcg_gpu_header(&p, BOX_PCG_H_WHENS) +
        (n[BOX_PCG_N_WHEN] - 1) * BOX_PCG_WHEN_WORDS];
    test_flt(pp_float(w[BOX_PCG_W_SLOPE]), 0.0f);
    test_flt(pp_float(w[BOX_PCG_W_SLOPE + 1]), 10.0f);
    test_uint(w[BOX_PCG_W_SLOPE + 3], 1);
    test_flt(pp_float(w[BOX_PCG_W_HEIGHT]), -100.0f);
    test_flt(pp_float(w[BOX_PCG_W_HEIGHT + 1]), 4.0f);
    test_uint(w[BOX_PCG_W_EDGE + 3], 0);
    test_uint(w[BOX_PCG_W_REL_COUNT], 0);
    const uint32_t *s = box_pcg_gpu_node(&p, roots[1].node);
    const uint32_t *ws = &words[box_pcg_gpu_header(&p, BOX_PCG_H_WHENS) +
        (s[BOX_PCG_N_WHEN] - 1) * BOX_PCG_WHEN_WORDS];
    test_flt(pp_float(ws[BOX_PCG_W_SLOPE]), 25.0f);
    test_flt(pp_float(ws[BOX_PCG_W_HEIGHT + 1]), 0.0f);
    test_uint(ws[BOX_PCG_W_HEIGHT + 3], 0);
    box_pcg_gpu_fini(&p);
    ecs_fini(world);
}
