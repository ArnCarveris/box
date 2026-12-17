/**
 * @file geometry/edit_points.c
 * @brief The points of an entity that an editor gives handles: the points of its Path3D and
 * Path2D and the elements of the lists of PlanPoint of its components and template props, and
 * the changes that insert and remove them, as script text.
 */

#include "paths.h"
#include "../std/std.h"
#include <stdio.h>

/** Points a list has at least after a removal: a polygon of a plan keeps three */
#define BOX_EDIT_POINTS_MIN_PLAN (3)

/** Depth of the structs that edit_points looks into for lists of PlanPoint */
#define BOX_EDIT_POINTS_DEPTH (4)

/** A list of PlanPoint in a value */
typedef struct box_edit_list_t {
    ecs_entity_t type;      /**< Type of the list: a vector or an array of PlanPoint */
    PlanPoint *points;      /**< The points */
    int32_t count;          /**< Number of points */
    bool vector;            /**< The list is an ecs_vec_t, else an array */
} box_edit_list_t;

/** Get a list of PlanPoint at a member of a value.
 *
 * @param world The world
 * @param type Type of the member
 * @param ptr The member
 * @param out Receives the list
 * @return Whether the member is such a list
 */
static bool box_edit_list(
    const ecs_world_t *world,
    ecs_entity_t type,
    void *ptr,
    box_edit_list_t *out)
{
    const EcsVector *v = ecs_get(world, type, EcsVector);
    const EcsArray *a = v ? NULL : ecs_get(world, type, EcsArray);
    bool result = false;
    if (v && v->type == ecs_id(PlanPoint)) {
        ecs_vec_t *vec = ptr;
        *out = (box_edit_list_t){ type, ecs_vec_first(vec), ecs_vec_count(vec), true };
        result = true;
    } else if (a && a->type == ecs_id(PlanPoint)) {
        *out = (box_edit_list_t){ type, ptr, a->count, false };
        result = true;
    }

    return result;
}

/** Find a list of PlanPoint by its member path in a value.
 *
 * @param world The world
 * @param type Type of the value
 * @param ptr The value
 * @param path Member path, members separated by dots
 * @param out Receives the list
 * @return Whether the value has such a list there
 */
static bool box_edit_list_find(
    const ecs_world_t *world,
    ecs_entity_t type,
    void *ptr,
    const char *path,
    box_edit_list_t *out)
{
    const EcsStruct *st = ecs_get(world, type, EcsStruct);
    const char *dot = path ? strchr(path, '.') : NULL;
    ecs_size_t len = dot ? (ecs_size_t)(dot - path) : (path ? ecs_os_strlen(path) : 0);
    bool result = false;
    int32_t i;
    if (!st || !len) {
        goto done;
    }

    const ecs_member_t *m = ecs_vec_first_t(&st->members, ecs_member_t);
    for (i = 0; i < ecs_vec_count(&st->members) && !result; i ++) {
        if (ecs_os_strlen(m[i].name) != len || ecs_os_strncmp(m[i].name, path, len)) {
            continue;
        }

        void *member = ECS_OFFSET(ptr, m[i].offset);
        result = dot ? box_edit_list_find(world, m[i].type, member, dot + 1, out) :
            box_edit_list(world, m[i].type, member, out);
    }

done:
    return result;
}

/** Append the points of the lists of PlanPoint of a value.
 *
 * @param world The world
 * @param component The component or template
 * @param type Type of the value
 * @param ptr The value
 * @param prefix Member path of the value, empty at the top
 * @param depth Structs above the value
 * @param out The EditPoint
 */
static void box_edit_points_plan(
    const ecs_world_t *world,
    ecs_entity_t component,
    ecs_entity_t type,
    void *ptr,
    const char *prefix,
    int32_t depth,
    ecs_vec_t *out)
{
    const EcsStruct *st = ecs_get(world, type, EcsStruct);
    int32_t i, j;
    if (!st || depth > BOX_EDIT_POINTS_DEPTH) {
        goto done;
    }

    const ecs_member_t *m = ecs_vec_first_t(&st->members, ecs_member_t);
    for (i = 0; i < ecs_vec_count(&st->members); i ++) {
        char *path = prefix[0] ? flecs_asprintf("%s.%s", prefix, m[i].name) :
            ecs_os_strdup(m[i].name);
        void *member = ECS_OFFSET(ptr, m[i].offset);
        box_edit_list_t list;
        if (box_edit_list(world, m[i].type, member, &list)) {
            for (j = 0; j < list.count; j ++) {
                EditPoint *p = ecs_vec_append_t(NULL, out, EditPoint);
                *p = (EditPoint){
                    .component = component, .list = ecs_os_strdup(path),
                    .member = flecs_asprintf("%s[%d]", path, j), .index = j,
                    .count = list.count, .kind = EditPointPlan,
                    .point = { list.points[j].x, 0, list.points[j].z }, .closed = true
                };
            }
        } else if (m[i].count <= 1) {
            box_edit_points_plan(world, component, m[i].type, member, path, depth + 1, out);
        }

        ecs_os_free(path);
    }

done:
    return;
}

/** Append the points of the Path3D or Path2D of an entity.
 *
 * @param world The world
 * @param e The entity
 * @param three Whether the path is a Path3D
 * @param xz Put the points of a Path2D in XZ, else in XY
 * @param out The EditPoint
 */
static void box_edit_points_path(
    const ecs_world_t *world,
    ecs_entity_t e,
    bool three,
    bool xz,
    ecs_vec_t *out)
{
    const Path3D *p3 = three ? ecs_get(world, e, Path3D) : NULL;
    const Path2D *p2 = three ? NULL : ecs_get(world, e, Path2D);
    bool valid = three ? box_path3_valid(p3) : box_path2_valid(p2);
    int32_t i;
    if (!valid) {
        goto done;
    }

    bool closed = three ? p3->closed : p2->closed;
    int32_t segments = three ? box_path3_count(p3) : box_path2_count(p2);
    int32_t count = segments + (closed ? 0 : 1);
    for (i = 0; i < count; i ++) {
        const float *v = NULL;
        if (three) {
            v = i ? ecs_vec_get_t(&p3->segments, PathSegment3D, i - 1)->end : p3->start;
        } else {
            v = i ? ecs_vec_get_t(&p2->segments, PathSegment2D, i - 1)->end : p2->start;
        }

        EditPoint *p = ecs_vec_append_t(NULL, out, EditPoint);
        *p = (EditPoint){
            .component = three ? ecs_id(Path3D) : ecs_id(Path2D), .list = ecs_os_strdup(""),
            .member = i ? flecs_asprintf("segments[%d].end", i - 1) : ecs_os_strdup("start"),
            .index = i, .count = count, .kind = three ? EditPointPath3D : EditPointPath2D,
            .closed = closed
        };

        if (three) {
            glm_vec3_copy(ECS_CONST_CAST(float*, v), p->point);
        } else if (xz) {
            p->point[0] = v[0];
            p->point[2] = v[1];
        } else {
            p->point[0] = v[0];
            p->point[1] = v[1];
        }
    }

done:
    return;
}

/** edit_points(e, xz): the points of the Path3D, the Path2D and the lists of PlanPoint of an
 * entity, in the order of its components.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity and whether a Path2D lies in XZ
 * @param result Receives the EditPoint
 */
static void box_edit_points_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t e = *(const ecs_entity_t*)argv[0].ptr;
    bool xz = *(const bool*)argv[1].ptr;
    int32_t i;
    (void)argc;
    if (!e || !ecs_is_alive(world, e)) {
        goto done;
    }

    if (ecs_has(world, e, Path3D)) {
        ecs_function_read(ctx, e, ecs_id(Path3D));
        box_edit_points_path(world, e, true, xz, result->ptr);
    } else if (ecs_has(world, e, Path2D)) {
        ecs_function_read(ctx, e, ecs_id(Path2D));
        box_edit_points_path(world, e, false, xz, result->ptr);
    }

    const ecs_type_t *type = ecs_get_type(world, e);
    for (i = 0; type && i < type->count; i ++) {
        ecs_id_t id = type->array[i];
        if (ECS_IS_PAIR(id) || !ecs_has(world, id, EcsStruct) || id == ecs_id(Path3D) ||
            id == ecs_id(Path2D))
        {
            continue;
        }

        void *ptr = ECS_CONST_CAST(void*, ecs_get_id(world, e, id));
        if (ptr) {
            ecs_function_read(ctx, e, id);
            box_edit_points_plan(world, id, id, ptr, "", 0, result->ptr);
        }
    }

done:
    return;
}

/** Copy a path value as a Path3D, so that one edit serves both kinds.
 *
 * @param world The world
 * @param e The entity
 * @param component Path3D or Path2D
 * @param out Receives the path, its segments owned
 * @return Whether the entity has the path
 */
static bool box_edit_path_copy(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t component,
    Path3D *out)
{
    bool result = false;
    int32_t i;
    ecs_os_memset_t(out, 0, Path3D);
    ecs_vec_init_t(NULL, &out->segments, PathSegment3D, 0);
    if (component == ecs_id(Path3D) && ecs_has(world, e, Path3D)) {
        const Path3D *p = ecs_get(world, e, Path3D);
        glm_vec3_copy(ECS_CONST_CAST(float*, p->start), out->start);
        out->closed = p->closed;
        out->closing = p->closing;
        out->quadratic_ends = p->quadratic_ends;
        ecs_vec_fini_t(NULL, &out->segments, PathSegment3D);
        out->segments = ecs_vec_copy_t(NULL, &p->segments, PathSegment3D);
        result = true;
    } else if (component == ecs_id(Path2D) && ecs_has(world, e, Path2D)) {
        const Path2D *p = ecs_get(world, e, Path2D);
        const PathSegment2D *s = ecs_vec_first_t(&p->segments, PathSegment2D);
        out->start[0] = p->start[0];
        out->start[1] = p->start[1];
        out->closed = p->closed;
        out->closing = p->closing;
        out->quadratic_ends = p->quadratic_ends;
        for (i = 0; i < ecs_vec_count(&p->segments); i ++) {
            *ecs_vec_append_t(NULL, &out->segments, PathSegment3D) = (PathSegment3D){
                .kind = s[i].kind, .end = { s[i].end[0], s[i].end[1], 0 },
                .control1 = { s[i].control1[0], s[i].control1[1], 0 },
                .control2 = { s[i].control2[0], s[i].control2[1], 0 }
            };
        }

        result = true;
    }

    return result;
}

/** Write a path edited as a Path3D as the script text of its component.
 *
 * @param world The world
 * @param component Path3D or Path2D
 * @param path The edited path
 * @return The text, to free with ecs_os_free
 */
static char* box_edit_path_text(
    const ecs_world_t *world,
    ecs_entity_t component,
    const Path3D *path)
{
    char *result = NULL;
    int32_t i;
    if (component == ecs_id(Path3D)) {
        result = ecs_ptr_to_expr(world, ecs_id(Path3D), path);
    } else {
        const PathSegment3D *s = ecs_vec_first_t(&path->segments, PathSegment3D);
        Path2D p = { .start = { path->start[0], path->start[1] }, .closed = path->closed,
            .quadratic_ends = path->quadratic_ends, .closing = path->closing };
        ecs_vec_init_t(NULL, &p.segments, PathSegment2D, 0);
        for (i = 0; i < ecs_vec_count(&path->segments); i ++) {
            *ecs_vec_append_t(NULL, &p.segments, PathSegment2D) = (PathSegment2D){
                .kind = s[i].kind, .end = { s[i].end[0], s[i].end[1] },
                .control1 = { s[i].control1[0], s[i].control1[1] },
                .control2 = { s[i].control2[0], s[i].control2[1] }
            };
        }

        result = ecs_ptr_to_expr(world, ecs_id(Path2D), &p);
        ecs_vec_fini_t(NULL, &p.segments, PathSegment2D);
    }

    return result;
}

/** Insert a point into a path before a point, at the middle of the curve to it.
 *
 * @param path The path, its segments owned
 * @param index The point, 1 to the number of points, which is the end of a closed path
 * @return Whether the point was inserted
 */
static bool box_edit_path_insert(
    Path3D *path,
    int32_t index)
{
    int32_t segments = box_path3_count(path);
    int32_t count = segments + (path->closed ? 0 : 1);
    int32_t own = ecs_vec_count(&path->segments);
    bool result = false;
    box_path_arc_t arc;
    int32_t last = path->closed ? count : count - 1;
    if (index < 1 || index > last || !box_path_arc_init3(path, &arc)) {
        goto done;
    }

    PathSegment3D seg = index - 1 < own ?
        *ecs_vec_get_t(&path->segments, PathSegment3D, index - 1) :
        (PathSegment3D){ .kind = ecs_vec_last_t(&path->segments, PathSegment3D)->kind };
    if (seg.kind == PathCubicBezier) {
        seg.kind = PathCatmullRom;
    }

    box_path_arc_eval(&arc, (arc.anchors[index - 1] + arc.anchors[index]) * 0.5f, seg.end, NULL);
    box_path_arc_fini(&arc);
    if (index - 1 < own) {
        PathSegment3D *at = ecs_vec_get_t(&path->segments, PathSegment3D, index - 1);
        if (at->kind == PathCubicBezier) {
            at->kind = PathCatmullRom;
        }
    }

    ecs_vec_append_t(NULL, &path->segments, PathSegment3D);
    PathSegment3D *s = ecs_vec_first_t(&path->segments, PathSegment3D);
    int32_t n = ecs_vec_count(&path->segments), i;
    int32_t at = index - 1 < own ? index - 1 : own;
    for (i = n - 1; i > at; i --) {
        s[i] = s[i - 1];
    }

    s[at] = seg;
    result = true;

done:
    return result;
}

/** Remove a point of a path. An open path keeps one segment, a closed path two.
 *
 * @param path The path, its segments owned
 * @param index The point
 * @return Whether the point was removed
 */
static bool box_edit_path_remove(
    Path3D *path,
    int32_t index)
{
    int32_t own = ecs_vec_count(&path->segments), i;
    int32_t count = box_path3_count(path) + (path->closed ? 0 : 1);
    bool result = false;
    PathSegment3D *s = ecs_vec_first_t(&path->segments, PathSegment3D);
    if (index < 0 || index >= count || own <= (path->closed ? 2 : 1)) {
        goto done;
    }

    int32_t at = index ? index - 1 : 0;
    if (!index) {
        glm_vec3_copy(s[0].end, path->start);
    }

    if (at < own) {
        for (i = at; i < own - 1; i ++) {
            s[i] = s[i + 1];
        }

        ecs_vec_remove_last(&path->segments);
        result = true;
    }

done:
    return result;
}

/** An edit function: insert or remove a point of a path or of a list of PlanPoint of an entity
 * on a copy, and return the member to set and its value as script text.
 *
 * @param ctx The call context, its ctx non-NULL to remove
 * @param argc Number of arguments
 * @param argv The entity, the component, the list and the index
 * @param result Receives the EditPointsChange, NULL member for no change
 */
static void box_edit_points_change_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t e = *(const ecs_entity_t*)argv[0].ptr;
    ecs_entity_t component = *(const ecs_entity_t*)argv[1].ptr;
    const char *list = *(const char**)argv[2].ptr;
    int32_t index = *(const int32_t*)argv[3].ptr, i;
    bool remove = ctx->ctx != NULL;
    EditPointsChange *out = result->ptr;
    Path3D path;
    box_edit_list_t points;
    (void)argc;
    if (!e || !component || !ecs_is_alive(world, e) || !ecs_is_alive(world, component) ||
        !ecs_has_id(world, e, component))
    {
        goto done;
    }

    if (component == ecs_id(Path3D) || component == ecs_id(Path2D)) {
        if (box_edit_path_copy(world, e, component, &path) && (remove ?
            box_edit_path_remove(&path, index) : box_edit_path_insert(&path, index)))
        {
            out->member = ecs_os_strdup("");
            out->value = box_edit_path_text(world, component, &path);
        }

        ecs_vec_fini_t(NULL, &path.segments, PathSegment3D);
    } else if (box_edit_list_find(world, component,
        ECS_CONST_CAST(void*, ecs_get_id(world, e, component)), list,
        &points) && points.vector)
    {
        ecs_vec_t copy;
        int32_t n = points.count;
        ecs_vec_init_t(NULL, &copy, PlanPoint, n + 1);
        for (i = 0; i < n; i ++) {
            *ecs_vec_append_t(NULL, &copy, PlanPoint) = points.points[i];
        }

        bool changed = false;
        if (remove && index >= 0 && index < n && n > BOX_EDIT_POINTS_MIN_PLAN) {
            PlanPoint *p = ecs_vec_first_t(&copy, PlanPoint);
            for (i = index; i < n - 1; i ++) {
                p[i] = p[i + 1];
            }

            ecs_vec_remove_last(&copy);
            changed = true;
        } else if (!remove && index >= 1 && index <= n && n >= 2) {
            PlanPoint a = points.points[index - 1], b = points.points[index % n];
            ecs_vec_append_t(NULL, &copy, PlanPoint);
            PlanPoint *p = ecs_vec_first_t(&copy, PlanPoint);
            for (i = n; i > index; i --) {
                p[i] = p[i - 1];
            }

            p[index] = (PlanPoint){ (a.x + b.x) * 0.5f, (a.z + b.z) * 0.5f };
            changed = true;
        }

        if (changed) {
            out->member = ecs_os_strdup(list);
            out->value = ecs_ptr_to_expr(world, points.type, &copy);
        }

        ecs_vec_fini_t(NULL, &copy, PlanPoint);
    }

done:
    if (!out->value) {
        out->value = ecs_os_strdup("");
    }
}

void box_geometry_edit_points_init(
    ecs_world_t *world)
{
    ecs_entity_t entity_t = ecs_id(ecs_entity_t), string_t = ecs_id(ecs_string_t);
    ecs_entity_t i32_t = ecs_id(ecs_i32_t), bool_t = ecs_id(ecs_bool_t);
    box_owned_hooks(world, EditPoint, BOX_OWNED_STR(EditPoint, list),
        BOX_OWNED_STR(EditPoint, member));
    box_owned_hooks(world, EditPointsChange, BOX_OWNED_STR(EditPointsChange, member),
        BOX_OWNED_STR(EditPointsChange, value));

    ecs_function(world, {
        .name = "edit_points",
        .return_type = flecs_script_vector_type(world, ecs_id(EditPoint)),
        .params = {{ .name = "entity", .type = entity_t }, { .name = "xz", .type = bool_t }},
        .callback = box_edit_points_fn, .reactive = true
    });
    ecs_function(world, {
        .name = "edit_points_insert", .return_type = ecs_id(EditPointsChange),
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = entity_t },
            { .name = "list", .type = string_t }, { .name = "index", .type = i32_t }
        },
        .callback = box_edit_points_change_fn
    });
    ecs_function(world, {
        .name = "edit_points_remove", .return_type = ecs_id(EditPointsChange),
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = entity_t },
            { .name = "list", .type = string_t }, { .name = "index", .type = i32_t }
        },
        .callback = box_edit_points_change_fn, .ctx = (void*)(intptr_t)1
    });
}
