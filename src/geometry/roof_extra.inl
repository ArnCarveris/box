static void box_roof_concave_faces(const box_roof_t *r, box_roof_faces_t *faces)
{
    vec4 v[BOX_ROOF_CORNERS];
    ecs_vec_t triangles;
    ecs_vec_init_t(NULL, &triangles, int, 0);
    for (int i = 0; i < r->count; i++) {
        v[i][0] = faces->v[i][0] = r->outer[i][0];
        v[i][1] = faces->v[i][1] = r->outer[i][1];
        v[i][2] = 0;
        v[i][3] = (i + 1) % r->count;
    }
    faces->vertex_count = r->count;
    if (box_triangulate(v, r->count, r->count, &triangles)) {
        const int *ix = ecs_vec_first(&triangles);
        for (int i = 0; i < ecs_vec_count(&triangles); i += 3) {
            box_roof_face_t *face = &faces->faces[faces->count++];
            *face = (box_roof_face_t){
                .count = 3, .v = { ix[i], ix[i + 1], ix[i + 2] }, .plane = ix[i]
            };
        }
    }
    ecs_vec_fini_t(NULL, &triangles, int);
}
