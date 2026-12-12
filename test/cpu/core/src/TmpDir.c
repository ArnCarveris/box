/**
 * @file TmpDir.c
 * @brief Tests for the temporary folder of a headless process.
 */

#include <box.h>
#include <app.h>
#include <bake_test.h>
#include <stdio.h>
#include "../../../../src/posix.h"
#include <sys/stat.h>

/** Why a case is skipped on Windows: its folder has no POSIX modes, owners or root checks */
#define BOX_TEST_POSIX_ONLY ("11 Nov 2026, POSIX modes and owners only")

void TmpDir_lifecycle(void) {
    // hardening/tmp_dir
#ifdef _WIN32
    test_quarantine(BOX_TEST_POSIX_ONLY);
#else
    ecs_world_t *first = ecs_init();
    ECS_IMPORT(first, Box);
    ecs_world_t *second = ecs_init();
    ECS_IMPORT(second, Box);

    char *target = flecs_asprintf("/tmp/box_core_outside_%d", (int)getpid());
    char *marker = flecs_asprintf("%s/marker", target);
    test_int(mkdir(target, 0700), 0);
    FILE *f = fopen(marker, "w");
    test_assert(f != NULL);
    fclose(f);

    ecs_singleton_set(first, App, { .headless = true, .frames = 1, .cpu_budget = 100 });
    char *argv[] = {"boxrun", "--headless", "--frames", "1"};
    test_int(box_app_parse(second, 4, argv), 0);

    char *dir = flecs_asprintf("/tmp/box/%d", (int)getpid());
    test_str(ecs_singleton_get(first, AppStatus)->tmp_dir, dir);
    test_str(ecs_singleton_get(second, AppStatus)->tmp_dir, dir);

    struct stat st;
    test_int(lstat(dir, &st), 0);
    test_assert(S_ISDIR(st.st_mode));
    test_int(st.st_mode & 07777, 0700);
    test_int(st.st_uid, geteuid());

    char *sub = flecs_asprintf("%s/session", dir);
    test_int(mkdir(sub, 0777), 0);
    char *file = flecs_asprintf("%s/capture.png", sub);
    f = fopen(file, "w");
    test_assert(f != NULL);
    fprintf(f, "data");
    fclose(f);
    char *link = flecs_asprintf("%s/link", dir);
    test_int(symlink(target, link), 0);

    ecs_fini(first);
    test_int(stat(dir, &st), 0);
    test_int(stat(file, &st), 0);
    test_str(ecs_singleton_get(second, AppStatus)->tmp_dir, dir);

    ecs_fini(second);
    test_assert(lstat(dir, &st) != 0);
    test_int(stat(marker, &st), 0);

    unlink(marker);
    rmdir(target);
    ecs_os_free(link);
    ecs_os_free(file);
    ecs_os_free(sub);
    ecs_os_free(dir);
    ecs_os_free(marker);
    ecs_os_free(target);
#endif
}

void TmpDir_root_of_user_accepted(void) {
    // hardening/tmp_dir
#ifdef _WIN32
    test_quarantine(BOX_TEST_POSIX_ONLY);
#else
    test_assert(box_app_tmp_root_problem(S_IFDIR | 0700, 501, 501) == NULL);
    test_assert(box_app_tmp_root_problem(S_IFDIR | 01777, 501, 501) == NULL);
#endif
}

void TmpDir_root_of_root_accepted(void) {
    // hardening/tmp_dir
#ifdef _WIN32
    test_quarantine(BOX_TEST_POSIX_ONLY);
#else
    test_assert(box_app_tmp_root_problem(S_IFDIR | 01777, 0, 501) == NULL);
    test_assert(box_app_tmp_root_problem(S_IFDIR | 0755, 0, 501) == NULL);
#endif
}

void TmpDir_root_of_other_user_refused(void) {
    // hardening/tmp_dir
#ifdef _WIN32
    test_quarantine(BOX_TEST_POSIX_ONLY);
#else
    test_assert(box_app_tmp_root_problem(S_IFDIR | 01777, 502, 501) != NULL);
    test_assert(box_app_tmp_root_problem(S_IFDIR | 0700, 502, 501) != NULL);
#endif
}

void TmpDir_root_writable_without_sticky_refused(void) {
    // hardening/tmp_dir
#ifdef _WIN32
    test_quarantine(BOX_TEST_POSIX_ONLY);
#else
    test_assert(box_app_tmp_root_problem(S_IFDIR | 0777, 0, 501) != NULL);
    test_assert(box_app_tmp_root_problem(S_IFDIR | 0770, 501, 501) != NULL);
#endif
}

void TmpDir_root_not_a_folder_refused(void) {
    // hardening/tmp_dir
#ifdef _WIN32
    test_quarantine(BOX_TEST_POSIX_ONLY);
#else
    test_assert(box_app_tmp_root_problem(S_IFLNK | 0777, 501, 501) != NULL);
    test_assert(box_app_tmp_root_problem(S_IFREG | 0600, 501, 501) != NULL);
#endif
}
