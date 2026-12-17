static void box_cut_upload(const BoxCutTable *table,
    box_draw_materials_t *m,
    box_render_packet_t *p,
    int base,
    int n,
    bool fresh)
{
    if (n <= 1) {
        return;
    }
    const vec4 *src = ecs_vec_first(&table->data);
    int prev = ecs_vec_count(&m->cut_data);
    if (m->cut_capacity != base || fresh) {
        prev = 0;
        m->cut_capacity = base;
    }
    ecs_vec_set_count_t(NULL, &m->cut_data, vec4, n);
    vec4 *dst = ecs_vec_first(&m->cut_data);
    const int max_gap = 4096 / sizeof(vec4);
    for (int i = 0; i < n;) {
        if (i < prev && !memcmp(dst[i], src[i], sizeof(vec4))) {
            i++;
            continue;
        }
        int first = i++;
        int end = i;
        while (i < n && i - end < max_gap) {
            if (i >= prev || memcmp(dst[i], src[i], sizeof(vec4))) {
                end = i + 1;
            }
            i++;
        }
        size_t bytes = (end - first) * sizeof(vec4);
        memcpy(dst + first, src + first, bytes);
        memcpy(box_render_packet_upload(
                   p, BOX_RENDER_BUFFER_CLIPS, (first + base) * sizeof(vec4), bytes),
            src + first, bytes);
    }
}
