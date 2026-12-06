/**
 * @file posix.c
 * @brief The POSIX calls of posix.h that box implements on top of unistd.h.
 */

#ifndef _WIN32

#include "posix.h"
#include <dirent.h>
#include <string.h>
#include <sys/stat.h>

/** Deepest folder level box_posix_rmtree_fd descends into */
#define BOX_POSIX_RMTREE_DEPTH (64)

void box_posix_rmtree_fd(
    int fd,
    int depth)
{
    DIR *dir = fdopendir(fd);
    struct dirent *entry;
    int removed;
    if (!dir) {
        close(fd);
        goto done;
    }

    do {
        removed = 0;
        rewinddir(dir);
        while ((entry = readdir(dir))) {
            struct stat st, child_st;
            int child;
            if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
                continue;
            }

            if (fstatat(dirfd(dir), entry->d_name, &st, AT_SYMLINK_NOFOLLOW)) {
                continue;
            }

            if (!S_ISDIR(st.st_mode)) {
                removed += !unlinkat(dirfd(dir), entry->d_name, 0);
                continue;
            }

            child = depth < BOX_POSIX_RMTREE_DEPTH ?
                openat(dirfd(dir), entry->d_name, BOX_POSIX_DIR_FLAGS) : -1;
            if (child >= 0 && !fstat(child, &child_st) &&
                child_st.st_dev == st.st_dev && child_st.st_ino == st.st_ino)
            {
                box_posix_rmtree_fd(child, depth + 1);
            } else if (child >= 0) {
                close(child);
            }

            removed += !unlinkat(dirfd(dir), entry->d_name, AT_REMOVEDIR);
        }
    } while (removed);

    closedir(dir);
done:
    return;
}

void box_posix_rmtree(
    const char *path,
    int depth)
{
    struct stat st;
    if (lstat(path, &st)) {
        goto done;
    }

    if (S_ISDIR(st.st_mode)) {
        int fd = depth <= BOX_POSIX_RMTREE_DEPTH ? open(path, BOX_POSIX_DIR_FLAGS) : -1;
        if (fd >= 0) {
            box_posix_rmtree_fd(fd, depth);
        }

        rmdir(path);
    } else if (S_ISLNK(st.st_mode)) {
        unlink(path);
    }

done:
    return;
}

#endif
