typedef struct pcg_path_ranges_t {
    int first[32], last[32];
    int count, limit;
    float step, pad;
} pcg_path_ranges_t;

static void pcg_path_span(pcg_path_ranges_t *ranges, float start, float stop)
{
    int first = (int)fmaxf(0, floorf(start / ranges->step - ranges->pad));
    int last = (int)fminf(ranges->limit, ceilf(stop / ranges->step + ranges->pad));
    int n = ranges->count;
    if (n && (ranges->last[n - 1] + 1 >= first || n == 32)) {
        ranges->last[n - 1] = last;
    } else {
        ranges->first[n] = first;
        ranges->last[n] = last;
        ranges->count++;
    }
}

static float pcg_path_distance_at(const box_path_arc_t *arc, float param)
{
    int lo = 0, hi = arc->samples - 1;
    while (hi - lo > 1) {
        int mid = (hi + lo) / 2;
        if (arc->params[mid] <= param) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    float t = (param - arc->params[lo]) / (arc->params[hi] - arc->params[lo]);
    return glm_lerp(arc->lengths[lo], arc->lengths[hi], t);
}

static void pcg_path_clip_span(pcg_path_ranges_t *ranges, const box_path_arc_t *arc,
    const double *bounds, vec2 *p, float u, float v, float start, float stop)
{
    int outside = 15;
    bool inside = true;
    for (int i = 0; i < 4; i++) {
        int side = (p[i][0] < bounds[0]) | ((p[i][1] < bounds[1]) << 1) |
            ((p[i][0] > bounds[2]) << 2) | ((p[i][1] > bounds[3]) << 3);
        outside &= side;
        inside &= !side;
    }
    if (outside) {
        return;
    }
    float mid = (u + v) * 0.5f;
    if (inside || stop - start <= 16 * ranges->step || mid <= u || mid >= v) {
        pcg_path_span(ranges, start, stop);
        return;
    }
    vec2 left[4], right[4], middle;
    for (int j = 0; j < 2; j++) {
        left[0][j] = p[0][j];
        left[1][j] = (p[0][j] + p[1][j]) * 0.5f;
        middle[j] = (p[1][j] + p[2][j]) * 0.5f;
        right[2][j] = (p[2][j] + p[3][j]) * 0.5f;
        right[3][j] = p[3][j];
        left[2][j] = (left[1][j] + middle[j]) * 0.5f;
        right[1][j] = (middle[j] + right[2][j]) * 0.5f;
        left[3][j] = right[0][j] = (left[2][j] + right[1][j]) * 0.5f;
    }
    float distance = pcg_path_distance_at(arc, mid);
    pcg_path_clip_span(ranges, arc, bounds, left, u, mid, start, distance);
    pcg_path_clip_span(ranges, arc, bounds, right, mid, v, distance, stop);
}

static void pcg_path_ranges(const double *bounds, const pcg_sections_t *sections,
    const PcgAlong *c, pcg_pose_t base, pcg_path_ranges_t *ranges)
{
    const box_path_arc_t *arc = sections->arc;
    if (c->mode == AlongPoints || !(ranges->step > 0) || ranges->limit < 32) {
        ranges->count = 1;
        ranges->first[0] = 0;
        ranges->last[0] = ranges->limit;
        return;
    }
    float width = fabsf(sections->width);
    for (int i = 0; i < sections->count; i++) {
        width = fmaxf(width, fabsf(sections->points[i].width));
    }
    float reach = fabsf(c->inset) + width * 0.5f + fmaxf(fabsf(c->offset.min), fabsf(c->offset.max));
    float cs = cosf(base.yaw), sn = sinf(base.yaw);
    ranges->pad = 2 + fmaxf(fabsf(c->jitter.min), fabsf(c->jitter.max));
    if (arc->closed && c->jitter.max) {
        pcg_path_span(ranges, 0, 0);
    }
    for (int i = 0; i < arc->count; i++) {
        vec2 p[4];
        float scale = 0;
        for (int j = 0; j < 4; j++) {
            const float *q = arc->cubics[i][j];
            p[j][0] = base.x + cs * q[0] + sn * q[2];
            p[j][1] = base.z - sn * q[0] + cs * q[2];
            scale = fmaxf(scale, fabsf(q[0]) + fabsf(q[2]));
        }
        float r = reach + 0.001f + 32 * FLT_EPSILON *
            (fabsf(base.x) + fabsf(base.z) + scale + reach);
        double expanded[] = { bounds[0] - r, bounds[1] - r, bounds[2] + r, bounds[3] + r };
        pcg_path_clip_span(ranges, arc, expanded, p, i, i + 1,
            arc->anchors[i], arc->anchors[i + 1]);
    }
    if (arc->closed && c->jitter.max) {
        pcg_path_span(ranges, arc->total, arc->total);
    }
}
