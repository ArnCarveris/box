static box_pcg_gpu_area_t* box_pcg_records_new(
    box_pcg_area_t *a)
{
    box_pcg_gpu_area_t *p = a->place = ecs_os_calloc_t(box_pcg_gpu_area_t);
    box_pcg_gpu_init(&p->program);
    ecs_map_init(&p->tiles, NULL);
    ecs_vec_init_t(NULL, &p->fixed, box_pcg_fixed_t, 0);
    ecs_vec_init_t(NULL, &p->scatters, box_pcg_scatter_t, 0);
    ecs_vec_init_t(NULL, &p->fixed_items, int32_t, 0);
    ecs_map_init(&p->fixed_ids, NULL);
    ecs_vec_init_t(NULL, &p->looks, box_pcg_look_t, 0);
    ecs_vec_init_t(NULL, &p->parts, box_pcg_part_t, 0);
    p->fixed_revision = -1;

    return p;
}

static box_pcg_tile_t* box_pcg_records_tile(
    box_pcg_gpu_area_t *p,
    uint64_t key)
{
    box_pcg_tile_t *t = ecs_os_calloc_t(box_pcg_tile_t);
    t->key = key;
    ecs_vec_init_t(NULL, &t->records, uint32_t, 0);
    ecs_vec_init_t(NULL, &t->entities, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &t->shown, uint8_t, 0);
    ecs_vec_init_t(NULL, &t->is_entity, uint8_t, 0);
    ecs_map_insert_ptr(&p->tiles, key, t);

    return t;
}

static void box_pcg_records_free(
    box_pcg_tile_t *t)
{
    ecs_vec_fini_t(NULL, &t->records, uint32_t);
    ecs_vec_fini_t(NULL, &t->entities, ecs_entity_t);
    ecs_vec_fini_t(NULL, &t->shown, uint8_t);
    ecs_vec_fini_t(NULL, &t->is_entity, uint8_t);
    ecs_os_free(t);
}

static void box_pcg_record_bounds(
    box_pcg_tile_t *t)
{
    const uint32_t *r = ecs_vec_first(&t->records);
    int32_t words = ecs_vec_count(&t->records);
    vec3 lo = {0}, hi = {0};
    t->max_scale = 0;
    for (int32_t i = 0; i < words; i += BOX_PCG_RECORD_WORDS) {
        vec3 v;
        float scale;
        ecs_os_memcpy_n(v, r + i, float, 3);
        ecs_os_memcpy_t(&scale, &r[i + 6], float);
        t->max_scale = fmaxf(t->max_scale, fabsf(scale));
        if (!i) {
            glm_vec3_copy(v, lo);
            glm_vec3_copy(v, hi);
        } else {
            glm_vec3_minv(v, lo, lo);
            glm_vec3_maxv(v, hi, hi);
        }
    }

    double square = 0;
    for (int32_t i = 0; i < 3; i ++) {
        t->record_center[i] = ((double)lo[i] + hi[i]) * 0.5;
        double half = (double)hi[i] - t->record_center[i];
        square += half * half;
    }

    t->record_radius = sqrt(square);
}
