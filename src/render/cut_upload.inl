static void box_cut_upload_range(box_render_packet_t *p, vec4 *dst, const vec4 *src,
    int base, int first, int end)
{
    size_t bytes = (end - first) * sizeof(vec4);
    memcpy(dst + first, src + first, bytes);
    memcpy(box_render_packet_upload(
               p, BOX_RENDER_BUFFER_CLIPS, (first + base) * sizeof(vec4), bytes),
        src + first, bytes);
}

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
    int prev = ecs_vec_count(&m->cut_data);
    bool reset = fresh || !prev || m->cut_base != base || m->cut_revision > table->revision;
    if (!reset && m->cut_revision == table->revision) {
        return;
    }
    uint64_t revision = m->cut_revision;
    m->cut_base = base;
    m->cut_revision = table->revision;
    ecs_vec_set_count_t(NULL, &m->cut_data, vec4, n);
    vec4 *dst = ecs_vec_first(&m->cut_data);
    const vec4 *src = ecs_vec_first(&table->data);
    if (reset) {
        box_cut_upload_range(p, dst, src, base, 0, n);
        return;
    }

    const uint64_t *pages = ecs_vec_first(&table->pages);
    int first = 0, end = 0;
    for (int i = 0; i < n; i += BoxCutPage) {
        int left = i, right = i + BoxCutPage < n ? i + BoxCutPage : n;
        if (right <= prev && (pages[i / BoxCutPage] <= revision ||
                !memcmp(dst + left, src + left, (right - left) * sizeof(vec4)))) {
            continue;
        }
        while (left < prev && left < right && !memcmp(dst[left], src[left], sizeof(vec4))) {
            left++;
        }
        while (right <= prev && right > left &&
            !memcmp(dst[right - 1], src[right - 1], sizeof(vec4))) {
            right--;
        }
        if (end && left - end > BoxCutPage) {
            box_cut_upload_range(p, dst, src, base, first, end);
            end = 0;
        }
        if (!end) {
            first = left;
        }
        end = right;
    }
    if (end) {
        box_cut_upload_range(p, dst, src, base, first, end);
    }
}
