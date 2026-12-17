static void box_terrain_stack_op(
    float *w,
    uint32_t op,
    float value,
    int32_t materials)
{
    uint32_t slice = (op >> BOX_TERRAIN_OP_SLICE) & 0xFFu;
    uint32_t blend = (op >> BOX_TERRAIN_OP_BLEND) & 0xFu;
    int32_t m;
    if (slice >= (uint32_t)materials) {
        goto done;
    }

    if (blend == BlendAdd) {
        w[slice] += value;
    } else if (blend == BlendMultiply) {
        w[slice] *= value;
    } else if (blend == BlendMax) {
        w[slice] = w[slice] > value ? w[slice] : value;
    } else {
        for (m = 0; m < materials; m ++) {
            w[m] *= 1.0f - value;
        }

        w[slice] += value;
    }

done:
    return;
}

static void box_terrain_stack_normalize(
    float *w,
    uint32_t fallback,
    int32_t materials)
{
    float sum = 0.0f;
    int32_t m;
    for (m = 0; m < materials; m ++) {
        sum += w[m];
    }

    for (m = 0; m < materials; m ++) {
        w[m] = sum > 1e-6f ? w[m] / sum : (uint32_t)m == fallback ? 1.0f : 0.0f;
    }
}

static void box_terrain_stack_composite(
    float *w,
    float *a,
    uint32_t op,
    float c,
    const uint32_t *keep,
    uint32_t fallback,
    int32_t materials)
{
    uint32_t first = (op >> BOX_TERRAIN_OP_SLICE) & 0xFFu;
    uint32_t mode = (op >> BOX_TERRAIN_OP_BLEND) & 0xFu;
    float sum = 0.0f, rest = 0.0f;
    int32_t m;
    box_terrain_stack_normalize(w, fallback, materials);
    for (m = 0; m < materials; m ++) {
        sum += a[m];
    }

    for (m = 0; sum > 1.0f && m < materials; m ++) {
        a[m] /= sum;
    }

    sum = sum > 1.0f ? 1.0f : sum;
    if (mode == AreaAdd) {
        for (m = 0; m < materials; m ++) {
            w[m] += c * a[m];
        }
    } else if (mode == AreaMultiply) {
        for (m = 0; m < materials; m ++) {
            w[m] *= 1.0f - c * a[m];
        }
    } else {
        for (m = 0; m < materials; m ++) {
            bool kept = (keep[m / 32] >> (m % 32)) & 1u;
            rest += kept ? 0.0f : w[m];
            w[m] = (1.0f - c) * w[m] + c * (a[m] + (kept ? (1.0f - sum) * w[m] : 0.0f));
        }

        w[first < (uint32_t)materials ? first : 0] += c * (1.0f - sum) * rest;
    }

    box_terrain_stack_normalize(w, fallback, materials);
    for (m = 0; m < materials; m ++) {
        a[m] = 0.0f;
    }
}

static void box_terrain_stack_store(
    float *w,
    bool last,
    uint32_t fallback,
    uint8_t *out,
    int32_t materials)
{
    float sum = 0.0f;
    int32_t m;
    for (m = 0; m < materials; m ++) {
        sum += w[m];
    }

    for (m = 0; m < materials; m ++) {
        float v = sum > 1e-6f ? w[m] / sum : last && (uint32_t)m == fallback ? 1.0f :
            last ? 0.0f : w[m];
        v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
        out[m] = (uint8_t)floorf(0.5f + 255.0f * v);
    }
}

static void box_terrain_stack_evaluate(
    const box_terrain_stack_t *stack,
    const uint8_t *rules,
    int32_t texels,
    uint8_t *raw,
    int32_t materials)
{
    int32_t t, p, k, m, n = texels * texels;
    for (t = 0; t < n; t ++) {
        float w[BOX_TERRAIN_MATERIALS], a[BOX_TERRAIN_MATERIALS];
        ecs_os_memset_n(w, 0, float, materials);
        ecs_os_memset_n(a, 0, float, materials);
        uint8_t *out = &raw[(size_t)t * (size_t)materials];
        for (p = 0; p < stack->passes; p ++) {
            for (m = 0; p && m < materials; m ++) {
                w[m] = (float)out[m] / 255.0f;
                a[m] = 0.0f;
            }

            for (k = 0; k < stack->count; k ++) {
                uint32_t op = stack->ops[k], input = op & BOX_TERRAIN_OP_INPUT;
                uint32_t kind = (op >> BOX_TERRAIN_OP_KIND) & 0x3u;
                int32_t image = (int32_t)(input / 4u);
                if (image < stack->first[p] || image >= stack->first[p + 1]) {
                    continue;
                }

                uint8_t byte = rules[((size_t)image * (size_t)n + (size_t)t) * 4u + input % 4u];
                float value = (float)byte / 255.0f;
                if (kind == BOX_TERRAIN_OP_COMPOSITE) {
                    box_terrain_stack_composite(w, a, op, value,
                        stack->keep[(op >> BOX_TERRAIN_OP_AREA) & 0xFu], stack->fallback,
                        materials);
                } else {
                    box_terrain_stack_op(kind == BOX_TERRAIN_OP_AREA_LAYER ? a : w, op, value,
                        materials);
                }
            }

            box_terrain_stack_store(w, p == stack->passes - 1, stack->fallback, out, materials);
        }
    }
}
