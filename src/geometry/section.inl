static box_sv surface_section(const box_surface_data_t *d, float v)
{
    int first = (int)sf(d, 8, 2);
    if (!first) {
        return sv(sf(d, 2, 0), sf(d, 2, 1), 0);
    }
    int count = (int)sf(d, 4, 1);
    float t = glm_clamp(v, 0, 1) * count;
    int i = t >= count ? count - 1 : (int)t;
    return sv_mix(sp(d, first + i), sp(d, first + i + 1), t - i);
}
