#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <string.h>
#include "mesh_cache.h"
#include "app.h"

static void Validation_logs(ecs_world_t *world, const char *expected)
{
    char *out = box_app_log_list(-3, 20);
    test_assert(out != NULL);
    test_assert(strstr(out, expected) != NULL);
    ecs_os_free(out);
}

void Validation_valid_mesh(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    ecs_set(world, entity, Box, {.x = 1, .y = 2, .z = 3});
    char *out = box_app_log_list(-3, 20);
    test_assert(out == NULL);
    ecs_os_free(out);
    ecs_fini(world);
}

void Validation_empty_mesh(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    ecs_set(world, entity, Box, {.x = 0, .y = 0, .z = 0});
    Validation_logs(world, "all triangles collapse after shape scale");
    ecs_fini(world);
}

void Validation_valid_to_empty(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    ecs_set(world, entity, Box, {.x = 1, .y = 2, .z = 3});
    test_flt(ecs_get(world, entity, ShapeMesh)->scale[0], 1);
    ecs_set(world, entity, Box, {.x = 0, .y = 0, .z = 0});
    test_flt(ecs_get(world, entity, ShapeMesh)->scale[0], 0);
    Validation_logs(world, "empty ShapeMesh on subject");
    ecs_fini(world);
}

void Validation_invalid_footprint(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    ecs_set(world, entity, BeveledPrism, {.depth = 1});
    Validation_logs(world, "invalid BeveledPrism on subject: footprint needs 3 or 4 vertices");
    ecs_fini(world);
}

void Validation_missing_profile(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    ecs_set(world, entity, ProfileExtrusion, {.depth = 1});
    test_assert(ecs_has_id(world, entity, ecs_lookup(world, "box.geometry.ShapeMesh")));
    Validation_logs(world, "invalid ProfileExtrusion on subject: missing Profile2D");
    ecs_fini(world);
}

void Validation_degenerate_path(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t path = ecs_entity(world, {.name = "path"});
    Path3D value = {0};
    ecs_vec_init_t(NULL, &value.segments, PathSegment3D, 0);
    *ecs_vec_append_t(NULL, &value.segments, PathSegment3D) =
        (PathSegment3D){.kind = PathLine};
    ecs_set_ptr(world, path, Path3D, &value);
    ecs_vec_fini_t(NULL, &value.segments, PathSegment3D);
    Validation_logs(world, "invalid Path3D on path: path is degenerate");
    ecs_fini(world);
}

void Validation_unsupported_sweep_inputs(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    ecs_set(world, entity, Sweep, {.profile = ecs_new(world), .contour = ecs_new(world)});
    Validation_logs(world, "invalid Sweep on subject: set exactly one of profile or contour");
    ecs_fini(world);
}

void Validation_valid_bevel(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    ecs_set(world, entity, Box, {.x = 1, .y = 2, .z = 3});
    ecs_set(world, entity, Bevel, {.top_front = 0.2f, .front_left = 0.1f, .segments = 4});
    char *out = box_app_log_list(-3, 20);
    test_assert(out == NULL);
    ecs_os_free(out);
    ecs_fini(world);
}

void Validation_negative_bevel(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    ecs_set(world, entity, Box, {.x = 1, .y = 2, .z = 3});
    ecs_set(world, entity, Bevel, {.top_front = 0.2f, .back_right = -0.1f, .segments = 4});
    Validation_logs(world, "invalid Bevel on subject: radii must not be negative");
    ecs_fini(world);
}

void Validation_infinite_bevel(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    ecs_set(world, entity, Box, {.x = 1, .y = 2, .z = 3});
    ecs_set(world, entity, Bevel, {.radius = INFINITY, .segments = 4});
    Validation_logs(world, "invalid Bevel on subject: radii must be finite");
    ecs_fini(world);
}

void Validation_bevel_before_box(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    ecs_set(world, entity, Bevel, {.top_front = 0.2f, .segments = 4});
    char *out = box_app_log_list(-3, 20);
    test_assert(out == NULL);
    ecs_os_free(out);
    ecs_set(world, entity, Box, {.x = 1, .y = 2, .z = 3});
    out = box_app_log_list(-3, 20);
    test_assert(out == NULL);
    ecs_os_free(out);
    test_assert(ecs_get(world, entity, ShapeMesh)->mesh != 0);
    ecs_fini(world);
}

static const char *Validation_surface_assets =
    "using box.geometry\n"
    "edge { Path2D: {start: {-1,-1}, segments: [{kind: Line, end: {1,-1}},"
    "{kind: Line, end: {1,1}}, {kind: Line, end: {-1,1}}], closed: true}}\n"
    "wall { Path2D: {start: {0.5,0}, segments: [{kind: Line, end: {1,0.5}},"
    "{kind: Line, end: {0.5,1}}]}}\n"
    "profile { Profile2D: {outer: edge}}\n"
    "route { Path3D: {segments: [{kind: Line, end: {0,1,0}}]}}\n";

static const char *Validation_surface_children[] = {
    "sweep", "loft", "lathe", "extrusion", "prism", "ellipsoid", "torus"
};

#define Validation_surface_count \
    ((int32_t)(sizeof(Validation_surface_children) / sizeof(Validation_surface_children[0])))

/* Returns the child of an instance spawned from a prefab child. Such a child has no name, only
 * an IsA pair to the prefab child. */
static ecs_entity_t Validation_spawned_child(
    ecs_world_t *world,
    ecs_entity_t instance,
    ecs_entity_t base_child)
{
    ecs_entity_t result = 0;
    ecs_iter_t it = ecs_children(world, instance);
    while (ecs_children_next(&it)) {
        for (int32_t i = 0; i < it.count; i ++) {
            if (ecs_has_pair(world, it.entities[i], EcsIsA, base_child)) {
                result = it.entities[i];
            }
        }
    }

    return result;
}

/* Checks that every child of the instance inherits the surface of its prefab child and
 * resolves to the mesh of the prefab child, and that nothing was logged. */
static void Validation_test_inherited_surfaces(
    ecs_world_t *world,
    ecs_entity_t prefab,
    ecs_entity_t instance)
{
    for (int32_t i = 0; i < Validation_surface_count; i ++) {
        const char *name = Validation_surface_children[i];
        ecs_entity_t base = ecs_lookup_child(world, prefab, name);
        test_assert(base != 0);
        const ShapeMesh *base_mesh = ecs_get(world, base, ShapeMesh);
        test_assert(base_mesh != NULL);
        test_assert(base_mesh->mesh != 0);

        ecs_entity_t child = Validation_spawned_child(world, instance, base);
        test_assert(child != 0);
        const ShapeMesh *mesh = ecs_get(world, child, ShapeMesh);
        test_assert(mesh != NULL);
        test_uint(mesh->mesh, base_mesh->mesh);
    }

    char *out = box_app_log_list(-3, 20);
    test_assert(out == NULL);
    ecs_os_free(out);
}

void Validation_inherited_surface_child(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    test_int(ecs_script_run(world, "assets", Validation_surface_assets, NULL), 0);
    ecs_entity_t edge = ecs_lookup(world, "edge"), wall = ecs_lookup(world, "wall");
    ecs_entity_t profile = ecs_lookup(world, "profile"), route = ecs_lookup(world, "route");

    ecs_entity_t prefab = ecs_entity(world, {.name = "Shapes"});
    ecs_add_id(world, prefab, EcsPrefab);
    ecs_entity_t children[Validation_surface_count];
    for (int32_t i = 0; i < Validation_surface_count; i ++) {
        children[i] = ecs_new_w_parent(world, prefab, Validation_surface_children[i]);
    }

    ecs_set(world, children[0], Sweep, {.path = route, .profile = profile,
        .scale = {1, 1}, .taper = 1, .cap_start = true, .cap_end = true});

    Loft loft = {.cap_start = true, .cap_end = true};
    ecs_vec_init_t(NULL, &loft.sections, LoftSection, 2);
    *ecs_vec_append_t(NULL, &loft.sections, LoftSection) =
        (LoftSection){.profile = profile, .scale = {1, 1}};
    *ecs_vec_append_t(NULL, &loft.sections, LoftSection) =
        (LoftSection){.profile = profile, .offset = {0, 2, 0}, .scale = {1, 1}};
    ecs_set_ptr(world, children[1], Loft, &loft);
    ecs_vec_fini_t(NULL, &loft.sections, LoftSection);

    ecs_set(world, children[2], Lathe, {.profile = wall});
    ecs_set(world, children[3], ProfileExtrusion, {.profile = profile, .depth = 0.2f,
        .cap_start = true, .cap_end = true});

    BeveledPrism prism = {.depth = 2, .inset = 0.2f, .bevel = 0.1f};
    ecs_vec_init_t(NULL, &prism.footprint, vec2, 4);
    ecs_vec_set_count_t(NULL, &prism.footprint, vec2, 4);
    vec2 points[4] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    memcpy(ecs_vec_first(&prism.footprint), points, sizeof(points));
    ecs_set_ptr(world, children[4], BeveledPrism, &prism);
    ecs_vec_fini_t(NULL, &prism.footprint, vec2);

    ecs_set(world, children[5], EllipsoidShell, {.radius = {1, 1, 1},
        .longitude_end = 6.2831853f, .latitude_start = -1.5707963f,
        .latitude_end = 1.5707963f});
    ecs_set(world, children[6], TorusShell, {.radius = 1, .tube = 0.25f,
        .ring_end = 6.2831853f, .tube_end = 6.2831853f});

    ecs_entity_t instance = ecs_new_w_pair(world, EcsIsA, prefab);
    Validation_test_inherited_surfaces(world, prefab, instance);
    ecs_fini(world);
}

void Validation_inherited_surface_child_script(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    test_int(ecs_script_run(world, "assets", Validation_surface_assets, NULL), 0);
    test_int(ecs_script_run(world, "shapes",
        "using box.geometry\n"
        "prefab Shapes {\n"
        "  sweep { Sweep: {path: route, profile: profile} }\n"
        "  loft { Loft: {sections: [{profile: profile},"
        " {profile: profile, offset: {0,2,0}}], cap_start: true, cap_end: true} }\n"
        "  lathe { Lathe: {profile: wall} }\n"
        "  extrusion { ProfileExtrusion: {profile: profile, depth: 0.2,"
        " cap_start: true, cap_end: true} }\n"
        "  prism { BeveledPrism: {footprint: [{-1,-1}, {1,-1}, {1,1}, {-1,1}],"
        " depth: 2, inset: 0.2, bevel: 0.1} }\n"
        "  ellipsoid { EllipsoidShell: {radius: {1,1,1}, longitude_end: 6.2831853,"
        " latitude_start: -1.5707963, latitude_end: 1.5707963} }\n"
        "  torus { TorusShell: {radius: 1, tube: 0.25, ring_end: 6.2831853,"
        " tube_end: 6.2831853} }\n"
        "}\n"
        "instance { (IsA, Shapes) }\n", NULL), 0);
    Validation_test_inherited_surfaces(world,
        ecs_lookup(world, "Shapes"), ecs_lookup(world, "instance"));
    ecs_fini(world);
}

void Validation_inherited_invalid_surface_child(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t prefab = ecs_entity(world, {.name = "Shapes"});
    ecs_add_id(world, prefab, EcsPrefab);
    ecs_entity_t child = ecs_new_w_parent(world, prefab, "extrusion");
    ecs_set(world, child, ProfileExtrusion, {.depth = 1});
    ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_new_w_pair(world, EcsIsA, prefab);

    char *out = box_app_log_list(-3, 20);
    test_assert(out != NULL);
    const char *expected = "invalid ProfileExtrusion on Shapes.extrusion: missing Profile2D";
    const char *first = strstr(out, expected);
    test_assert(first != NULL);
    test_assert(strstr(first + 1, "invalid ProfileExtrusion") == NULL);
    ecs_os_free(out);
    ecs_fini(world);
}

void Validation_negative_bevel_rims(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    ecs_set(world, entity, Cylinder, {.segments = 24, .length = 2, .radius = 1});
    ecs_set(world, entity, Bevel, {.top = 0.2f, .bottom = -0.1f, .segments = 4});
    Validation_logs(world, "invalid Bevel on subject: radii must not be negative");
    ecs_set(world, entity, Bevel, {.top = -0.2f, .segments = 4});
    Validation_logs(world, "invalid Bevel on subject: radii must not be negative");
    ecs_fini(world);
}

void Validation_infinite_bevel_rims(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    ecs_set(world, entity, Tube, {.segments = 24, .length = 2, .radius = 1, .thickness = 0.2f});
    ecs_set(world, entity, Bevel, {.top = INFINITY, .segments = 4});
    Validation_logs(world, "invalid Bevel on subject: radii must be finite");
    ecs_set(world, entity, Bevel, {.bottom = NAN, .segments = 4});
    Validation_logs(world, "invalid Bevel on subject: radii must be finite");
    test_assert(ecs_get(world, entity, ShapeMesh)->mesh != 0);
    ecs_fini(world);
}

void Validation_profile_segments(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    test_int(ecs_script_run(world, "profiles",
        "using box.geometry\n"
        "lens { Path2D: {start: {1,0}, segments: ["
        "{kind: CubicBezier, end: {-1,0}, control1: {1,1.333}, control2: {-1,1.333}},"
        "{kind: CubicBezier, end: {1,0}, control1: {-1,-1.333}, control2: {1,-1.333}}], closed: true}}\n"
        "profile { Profile2D: {outer: lens}}\n"
        "subject { Loft: {sections: [{profile: profile}, {profile: profile, offset: {0,2,0}}], segments: 1}}\n",
        NULL), 0);
    Validation_logs(world, "invalid Loft on subject: closed path needs at least three distinct points");
    ecs_fini(world);
}

/** Set a Mesh3 of one triangle on an entity with a number of colors, data0 and data1 values.
 *
 * @param world The world
 * @param e The entity
 * @param colors Number of colors
 * @param data0 Number of data0 values
 * @param data1 Number of data1 values
 */
static void Validation_mesh3_set(
    ecs_world_t *world,
    ecs_entity_t e,
    int32_t colors,
    int32_t data0,
    int32_t data1)
{
    Mesh3 m = {0};
    ecs_vec_init_t(NULL, &m.vertices, vec3, 3);
    ecs_vec_set_count_t(NULL, &m.vertices, vec3, 3);
    vec3 *p = ecs_vec_first_t(&m.vertices, vec3);
    for (int i = 0; i < 3; i ++) {
        glm_vec3_copy((vec3){ (float)(i == 1), (float)(i == 2), 0.0f }, p[i]);
    }

    if (colors) {
        ecs_vec_init_t(NULL, &m.colors, rgba, colors);
        ecs_vec_set_count_t(NULL, &m.colors, rgba, colors);
        ecs_os_memset(ecs_vec_first(&m.colors), 255, colors * ECS_SIZEOF(rgba));
    }

    if (data0) {
        ecs_vec_init_t(NULL, &m.data0, vec4, data0);
        ecs_vec_set_count_t(NULL, &m.data0, vec4, data0);
        ecs_os_memset(ecs_vec_first(&m.data0), 0, data0 * ECS_SIZEOF(vec4));
    }

    if (data1) {
        ecs_vec_init_t(NULL, &m.data1, vec4, data1);
        ecs_vec_set_count_t(NULL, &m.data1, vec4, data1);
        ecs_os_memset(ecs_vec_first(&m.data1), 0, data1 * ECS_SIZEOF(vec4));
    }

    ecs_set_ptr(world, e, Mesh3, &m);
    ecs_vec_fini_t(NULL, &m.vertices, vec3);
    ecs_vec_fini_t(NULL, &m.colors, rgba);
    ecs_vec_fini_t(NULL, &m.data0, vec4);
    ecs_vec_fini_t(NULL, &m.data1, vec4);
}

void Validation_mesh3_data_valid(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    Validation_mesh3_set(world, entity, 3, 3, 3);
    char *out = box_app_log_list(-3, 20);
    test_assert(out == NULL);
    ecs_os_free(out);
    ecs_fini(world);
}

void Validation_mesh3_data0_count(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    Validation_mesh3_set(world, entity, 0, 2, 0);
    Validation_logs(world, "invalid Mesh3 on subject: data0 has 2 values for 3 vertices");
    ecs_fini(world);
}

void Validation_mesh3_data1_count(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    Validation_mesh3_set(world, entity, 0, 3, 4);
    Validation_logs(world, "invalid Mesh3 on subject: data1 has 4 values for 3 vertices");
    ecs_fini(world);
}

void Validation_mesh3_colors_count(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    ecs_entity_t entity = ecs_entity(world, {.name = "subject"});
    Validation_mesh3_set(world, entity, 1, 0, 0);
    Validation_logs(world, "invalid Mesh3 on subject: colors has 1 values for 3 vertices");
    ecs_fini(world);
}

/** The shape of a template is a prefab of the script that declares the template, and another
 * script makes instances of it. Evaluating the first script again makes the prefab again: the
 * instances follow it without an error. */
void Validation_profile_of_reloaded_script(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    const char *lib_code =
        "using box.geometry\n"
        "assets {\n"
        "  prefab Shape {\n"
        "    Path2D: {start: {0.2, 0}, segments: [{kind: Line, end: {0.2, 0.6}}]}\n"
        "  }\n"
        "  template Barrel {\n"
        "    staves { Lathe: {profile: Shape} }\n"
        "  }\n"
        "}\n";
    ecs_entity_t lib = ecs_script(world, {
        .entity = ecs_entity(world, {.name = "lib"}),
        .code = lib_code
    });
    test_assert(lib != 0);
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, {.name = "scene"}),
        .code = "using assets\nfor i in 0..2 {\n  Barrel() {}\n}\n"
    });
    test_assert(scene != 0);
    char *out = box_app_log_list(-3, 20);
    test_assert(out == NULL);

    test_int(ecs_script_update(world, lib, 0, lib_code), 0);
    out = box_app_log_list(-3, 20);
    if (out) {
        printf("%s\n", out);
    }
    test_assert(out == NULL);

    ecs_entity_t shape = ecs_lookup(world, "assets.Shape");
    test_assert(shape != 0);
    ecs_iter_t it = ecs_each(world, Lathe);
    int32_t count = 0;
    while (ecs_each_next(&it)) {
        const Lathe *lathe = ecs_field(&it, Lathe, 0);
        for (int32_t i = 0; i < it.count; i ++) {
            if (!ecs_has_id(world, it.entities[i], EcsPrefab)) {
                test_uint(lathe[i].profile, shape);
                count ++;
            }
        }
    }
    test_int(count, 2);
    ecs_fini(world);
}

/** An entity of another script uses the shape of a script that is evaluated again: it follows the
 * new shape without an error. */
void Validation_profile_of_reloaded_script_entity(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    const char *lib_code =
        "using box.geometry\n"
        "assets {\n"
        "  prefab Shape {\n"
        "    Path2D: {start: {0.2, 0}, segments: [{kind: Line, end: {0.2, 0.6}}]}\n"
        "  }\n"
        "}\n";
    ecs_entity_t lib = ecs_script(world, {
        .entity = ecs_entity(world, {.name = "lib"}),
        .code = lib_code
    });
    test_assert(lib != 0);
    ecs_entity_t scene = ecs_script(world, {
        .entity = ecs_entity(world, {.name = "scene"}),
        .code = "using box.geometry\nbarrel { Lathe: {profile: assets.Shape} }\n"
    });
    test_assert(scene != 0);
    char *out = box_app_log_list(-3, 20);
    test_assert(out == NULL);
    ecs_entity_t barrel = ecs_lookup(world, "barrel");
    test_assert(barrel != 0);
    test_assert(ecs_get(world, barrel, ShapeMesh)->mesh != 0);

    test_int(ecs_script_update(world, lib, 0, lib_code), 0);
    out = box_app_log_list(-3, 20);
    if (out) {
        printf("%s\n", out);
    }
    test_assert(out == NULL);

    ecs_entity_t shape = ecs_lookup(world, "assets.Shape");
    barrel = ecs_lookup(world, "barrel");
    test_assert(shape != 0);
    test_assert(barrel != 0);
    test_uint(ecs_get(world, barrel, Lathe)->profile, shape);
    test_assert(ecs_get(world, barrel, ShapeMesh)->mesh != 0);
    ecs_fini(world);
}

/** Deleting the profile of a Lathe leaves the Lathe without a mesh, which is not an error. Setting
 * the Lathe to a profile without a path is. */
void Validation_deleted_profile(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    test_int(ecs_script_run(world, "profiles",
        "using box.geometry\n"
        "shape { Path2D: {start: {0.2, 0}, segments: [{kind: Line, end: {0.2, 0.6}}]} }\n"
        "subject { Lathe: {profile: shape} }\n",
        NULL), 0);
    char *out = box_app_log_list(-3, 20);
    test_assert(out == NULL);
    ecs_entity_t shape = ecs_lookup(world, "shape");
    ecs_entity_t subject = ecs_lookup(world, "subject");
    test_assert(ecs_get(world, subject, ShapeMesh)->mesh != 0);

    ecs_delete(world, shape);
    out = box_app_log_list(-3, 20);
    if (out) {
        printf("%s\n", out);
    }
    test_assert(out == NULL);
    test_uint(ecs_get(world, subject, ShapeMesh)->mesh, 0);

    ecs_set(world, subject, Lathe, {.profile = ecs_new(world)});
    Validation_logs(world, "invalid Lathe on subject: missing Path2D with at least one segment");
    ecs_fini(world);
}

/** Deleting the outer path of the profile of a ProfileExtrusion leaves the extrusion without a
 * mesh, which is not an error. */
void Validation_deleted_outer_path(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    test_int(ecs_script_run(world, "profiles",
        "using box.geometry\n"
        "square { Path2D: {start: {-1, -1}, segments: ["
        "{kind: Line, end: {1, -1}}, {kind: Line, end: {1, 1}}, {kind: Line, end: {-1, 1}}], "
        "closed: true} }\n"
        "profile { Profile2D: {outer: square} }\n"
        "subject { ProfileExtrusion: {profile: profile, depth: 1} }\n",
        NULL), 0);
    char *out = box_app_log_list(-3, 20);
    test_assert(out == NULL);
    ecs_entity_t square = ecs_lookup(world, "square");
    ecs_entity_t profile = ecs_lookup(world, "profile");
    ecs_entity_t subject = ecs_lookup(world, "subject");
    test_assert(ecs_get(world, subject, ShapeMesh)->mesh != 0);

    ecs_delete(world, square);
    out = box_app_log_list(-3, 20);
    if (out) {
        printf("%s\n", out);
    }
    test_assert(out == NULL);
    test_assert(ecs_is_alive(world, profile));
    test_uint(ecs_get(world, subject, ShapeMesh)->mesh, 0);
    ecs_fini(world);
}

/** A Lathe whose profile is an entity without a Path2D is invalid. */
void Validation_profile_without_path(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxApp);
    test_int(ecs_script_run(world, "profiles",
        "using box.geometry\n"
        "shape {}\n"
        "subject { Lathe: {profile: shape} }\n",
        NULL), 0);
    Validation_logs(world, "invalid Lathe on subject: missing Path2D with at least one segment");
    ecs_fini(world);
}
