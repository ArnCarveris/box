/**
 * @file FileName.c
 * @brief Tests for box_file_relative, the name box gives the file of a path in a project.
 */

#include <box.h>
#include <bake_test.h>
#include <watch.h>
#include <stdio.h>
#include <string.h>
#include "../../../../src/posix.h"
#include <sys/stat.h>

void FileName_relative_kept(void) {
    ecs_os_set_api_defaults();
    char cwd[4096], dir[] = "/tmp/box_name_XXXXXX";
    test_assert(getcwd(cwd, sizeof(cwd)) != NULL);
    test_assert(mkdtemp(dir) != NULL);
    test_int(chdir(dir), 0);
    test_int(mkdir("etc", 0700), 0);
    test_int(mkdir("etc/scenes", 0700), 0);
    const char *cases[][2] = {
        { "etc/scenes/a.flecs", "etc/scenes/a.flecs" },
        { "./etc//scenes/./a.flecs", "etc/scenes/a.flecs" },
        { "etc/x/../scenes/a.flecs", "etc/scenes/a.flecs" },
        { "a.flecs", "a.flecs" },
        { "no_such/a.flecs", "no_such/a.flecs" },
        { "", "" }
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(cases) / sizeof(cases[0])); i ++) {
        char *name = box_file_relative(cases[i][0]);
        test_str(name, cases[i][1]);
        ecs_os_free(name);
    }

    test_assert(box_file_relative(NULL) == NULL);
    test_int(rmdir("etc/scenes"), 0);
    test_int(rmdir("etc"), 0);
    test_int(chdir(cwd), 0);
    test_int(rmdir(dir), 0);
}

void FileName_relative_in_cwd(void) {
    ecs_os_set_api_defaults();
    char cwd[4096], dir[] = "/tmp/box_name_XXXXXX", here[4096];
    test_assert(getcwd(cwd, sizeof(cwd)) != NULL);
    test_assert(mkdtemp(dir) != NULL);
    test_int(chdir(dir), 0);
    test_assert(getcwd(here, sizeof(here)) != NULL);
    test_int(mkdir("etc", 0700), 0);
    FILE *f = fopen("etc/s.flecs", "w");
    test_assert(f != NULL);
    fclose(f);

    char *abs = flecs_asprintf("%s/etc/s.flecs", here);
    char *name = box_file_relative(abs);
    test_str(name, "etc/s.flecs");
    ecs_os_free(name);
    ecs_os_free(abs);

    abs = flecs_asprintf("%s/etc/./s.flecs", dir);
    name = box_file_relative(abs);
    test_str(name, "etc/s.flecs");
    ecs_os_free(name);
    ecs_os_free(abs);

    abs = flecs_asprintf("%s//etc/new.flecs", here);
    name = box_file_relative(abs);
    test_str(name, "etc/new.flecs");
    ecs_os_free(name);
    ecs_os_free(abs);

    name = box_file_relative("../etc/s.flecs");
    test_assert(name != NULL);
    test_assert(name[0] == '/');
    ecs_os_free(name);

    test_int(remove("etc/s.flecs"), 0);
    test_int(rmdir("etc"), 0);
    test_int(chdir(cwd), 0);
    test_int(rmdir(dir), 0);
}

void FileName_relative_in_ancestor(void) {
    ecs_os_set_api_defaults();
    char cwd[4096], dir[] = "/tmp/box_name_XXXXXX", root[4096];
    test_assert(getcwd(cwd, sizeof(cwd)) != NULL);
    test_assert(mkdtemp(dir) != NULL);
    test_int(chdir(dir), 0);
    test_assert(getcwd(root, sizeof(root)) != NULL);
    test_int(mkdir("etc", 0700), 0);
    test_int(mkdir("etc/scenes", 0700), 0);
    test_int(mkdir("apps", 0700), 0);
    test_int(mkdir("apps/run", 0700), 0);
    FILE *f = fopen("etc/scenes/s.flecs", "w");
    test_assert(f != NULL);
    fclose(f);
    test_int(chdir("apps/run"), 0);

    char *abs = flecs_asprintf("%s/etc/scenes/s.flecs", root);
    char *name = box_file_relative(abs);
    test_str(name, "etc/scenes/s.flecs");
    char *found = box_file_locate_cwd(name);
    test_str(found, abs);
    ecs_os_free(found);
    ecs_os_free(name);
    ecs_os_free(abs);

    abs = flecs_asprintf("%s/etc/scenes/s.flecs", dir);
    name = box_file_relative(abs);
    test_str(name, "etc/scenes/s.flecs");
    ecs_os_free(name);
    ecs_os_free(abs);

    name = box_file_relative("../../etc/scenes/s.flecs");
    test_str(name, "etc/scenes/s.flecs");
    ecs_os_free(name);

    name = box_file_relative("etc/scenes/s.flecs");
    test_str(name, "etc/scenes/s.flecs");
    ecs_os_free(name);

    abs = flecs_asprintf("%s/etc/scenes/new.flecs", root);
    name = box_file_relative(abs);
    test_str(name, "etc/scenes/new.flecs");
    ecs_os_free(name);
    ecs_os_free(abs);

    abs = flecs_asprintf("%s/apps/run/x.flecs", root);
    name = box_file_relative(abs);
    test_str(name, "apps/run/x.flecs");
    ecs_os_free(name);
    ecs_os_free(abs);

    name = box_file_relative("x.flecs");
    test_str(name, "apps/run/x.flecs");
    ecs_os_free(name);

    test_int(chdir(root), 0);
    test_int(remove("etc/scenes/s.flecs"), 0);
    test_int(rmdir("etc/scenes"), 0);
    test_int(rmdir("etc"), 0);
    test_int(rmdir("apps/run"), 0);
    test_int(rmdir("apps"), 0);
    test_int(chdir(cwd), 0);
    test_int(rmdir(dir), 0);
}

void FileName_relative_shadowed(void) {
    ecs_os_set_api_defaults();
    char cwd[4096], dir[] = "/tmp/box_name_XXXXXX", root[4096];
    test_assert(getcwd(cwd, sizeof(cwd)) != NULL);
    test_assert(mkdtemp(dir) != NULL);
    test_int(chdir(dir), 0);
    test_assert(getcwd(root, sizeof(root)) != NULL);
    test_int(mkdir("etc", 0700), 0);
    test_int(mkdir("apps", 0700), 0);
    test_int(mkdir("apps/run", 0700), 0);
    test_int(mkdir("apps/run/data", 0700), 0);
    test_int(mkdir("data", 0700), 0);
    FILE *f = fopen("data/s.flecs", "w");
    test_assert(f != NULL);
    fclose(f);
    f = fopen("apps/run/data/s.flecs", "w");
    test_assert(f != NULL);
    fclose(f);
    test_int(chdir("apps/run"), 0);

    char *abs = flecs_asprintf("%s/data/s.flecs", root);
    char *name = box_file_relative(abs);
    test_str(name, abs);
    ecs_os_free(name);
    ecs_os_free(abs);

    abs = flecs_asprintf("%s/apps/run/data/s.flecs", root);
    name = box_file_relative(abs);
    test_str(name, "apps/run/data/s.flecs");
    ecs_os_free(name);
    ecs_os_free(abs);

    name = box_file_relative("data/s.flecs");
    test_str(name, "apps/run/data/s.flecs");
    ecs_os_free(name);

    test_int(chdir(root), 0);
    test_int(remove("data/s.flecs"), 0);
    test_int(remove("apps/run/data/s.flecs"), 0);
    test_int(rmdir("data"), 0);
    test_int(rmdir("apps/run/data"), 0);
    test_int(rmdir("apps/run"), 0);
    test_int(rmdir("apps"), 0);
    test_int(rmdir("etc"), 0);
    test_int(chdir(cwd), 0);
    test_int(rmdir(dir), 0);
}

void FileName_relative_outside_project(void) {
    ecs_os_set_api_defaults();
    char cwd[4096], dir[] = "/tmp/box_name_XXXXXX", other[] = "/tmp/box_name_XXXXXX";
    char root[4096];
    test_assert(getcwd(cwd, sizeof(cwd)) != NULL);
    test_assert(mkdtemp(dir) != NULL);
    test_assert(mkdtemp(other) != NULL);
    test_int(chdir(dir), 0);
    test_assert(getcwd(root, sizeof(root)) != NULL);
    test_int(mkdir("etc", 0700), 0);
    test_int(mkdir("apps", 0700), 0);
    test_int(chdir("apps"), 0);

    char *abs = flecs_asprintf("%s/s.flecs", other);
    FILE *f = fopen(abs, "w");
    test_assert(f != NULL);
    fclose(f);
    char *name = box_file_relative(abs);
    test_str(name, abs);
    ecs_os_free(name);

    char *messy = flecs_asprintf("%s/./x/../s.flecs", other);
    name = box_file_relative(messy);
    test_str(name, abs);
    ecs_os_free(name);
    ecs_os_free(messy);

    test_int(remove(abs), 0);
    ecs_os_free(abs);
    test_int(chdir(root), 0);
    test_int(rmdir("apps"), 0);
    test_int(rmdir("etc"), 0);
    test_int(chdir(cwd), 0);
    test_int(rmdir(dir), 0);
    test_int(rmdir(other), 0);
}
