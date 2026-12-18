static void box_roof_edge_point(
    const double a[2],
    const double b[2],
    int32_t i,
    int32_t steps,
    double out[2])
{
    if (!i || i == steps) {
        const double *corner = i ? b : a;
        out[0] = corner[0];
        out[1] = corner[1];
        return;
    }

    bool forward = a[0] < b[0] || (a[0] == b[0] && a[1] < b[1]);
    const double *s = forward ? a : b, *e = forward ? b : a;
    double t = (double)(forward ? i : steps - i) / steps;
    out[0] = s[0] + (e[0] - s[0]) * t;
    out[1] = s[1] + (e[1] - s[1]) * t;
}

static bool box_roof_corner_fan(
    const box_roof_faces_t *faces,
    const box_roof_face_t *face)
{
    const double *c = faces->v[face->v[0]];
    for (int32_t i = 1; i + 1 < face->count; i ++) {
        const double *a = faces->v[face->v[i]], *b = faces->v[face->v[i + 1]];
        double area = (a[0] - c[0]) * (b[1] - c[1]) - (b[0] - c[0]) * (a[1] - c[1]);
        if (area <= 1e-9) {
            return false;
        }
    }

    return true;
}
