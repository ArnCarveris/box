static void box_prism_grid(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    if (!key->i[2]) {
        return;
    }

    const vec4 *p = in->surface->p;
    if (p[1][2] > 0) {
        box_surface_grid(in, key, mesh);
        return;
    }

    float depth = p[1][1], bevel = p[1][0];
    int sides = (int)p[0][2], cols = sides * 4;
    const float edge[] = {0, 0.125f, 0.5f, 0.875f};
    float u[17];
    for (int x = 0; x <= cols; x ++) {
        u[x] = ((float)(x / 4) + edge[x % 4]) / sides;
    }

    const float rows[] = {0, 1.0f / 6, 0.25f, 1.0f / 3, 2.0f / 3, 0.75f, 5.0f / 6, 1};
    int last = -1;
    for (int y = 0; y < 8 && depth > 0; y ++) {
        float v = rows[y];
        if (!bevel && v != 0.25f && v != 0.75f) {
            continue;
        }
        if (bevel * 2 >= depth && v > 0.25f && v < 0.75f) {
            last = -1;
            continue;
        }

        int row = mesh->vertex_count;
        for (int x = 0; x <= cols; x ++) {
            box_mesh_vertex(mesh, (vec3){u[x], v, 0}, (vec3){0}, u[x], v);
            if (last >= 0 && x) {
                box_mesh_triangle(mesh, last + x - 1, row + x - 1, last + x);
                box_mesh_triangle(mesh, last + x, row + x - 1, row + x);
            }
        }
        last = row;
    }

    for (int region = 2; region <= 3; region ++) {
        box_mesh_vertex(mesh, (vec3){0, 1, (float)region}, (vec3){0}, 0, 1);
        for (int x = 1; x <= cols; x ++) {
            int center = mesh->vertex_count;
            box_mesh_vertex(mesh, (vec3){u[x], 0, (float)region}, (vec3){0}, u[x], 0);
            box_mesh_vertex(mesh, (vec3){u[x], 1, (float)region}, (vec3){0}, u[x], 1);
            int winding = region == 2 ? 1 : -1;
            box_mesh_triangle(mesh, center, center - winding, center + winding);
        }
    }
}
