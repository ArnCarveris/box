/**
 * @file dirent_test.h
 * @brief The dirent calls the tests list folders with, on Windows over _findfirst.
 */

#ifndef BOX_TEST_DIRENT_H
#define BOX_TEST_DIRENT_H

#ifdef _WIN32
#include <io.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/** An entry of a folder */
struct dirent {
    char d_name[260];           /**< Its name */
};

/** An open folder */
typedef struct DIR {
    intptr_t handle;            /**< Search handle of _findfirst */
    struct _finddata_t data;    /**< The next entry */
    int more;                   /**< data holds an entry not read yet */
    struct dirent entry;        /**< The last entry read */
} DIR;

/** Open a folder.
 *
 * @param path The folder
 * @return The open folder, NULL when it does not exist
 */
static inline DIR* opendir(
    const char *path)
{
    DIR *result = calloc(1, sizeof(DIR));
    char pattern[1024];
    snprintf(pattern, sizeof(pattern), "%s/*", path);
    result->handle = _findfirst(pattern, &result->data);
    result->more = result->handle != -1;
    if (!result->more) {
        free(result);
        result = NULL;
    }

    return result;
}

/** Read the next entry of a folder.
 *
 * @param d The open folder
 * @return The entry, valid until the next call, NULL after the last
 */
static inline struct dirent* readdir(
    DIR *d)
{
    struct dirent *result = NULL;
    if (d->more) {
        snprintf(d->entry.d_name, sizeof(d->entry.d_name), "%s", d->data.name);
        d->more = !_findnext(d->handle, &d->data);
        result = &d->entry;
    }

    return result;
}

/** Close a folder.
 *
 * @param d The open folder
 * @return 0
 */
static inline int closedir(
    DIR *d)
{
    _findclose(d->handle);
    free(d);

    return 0;
}

#else
#include <dirent.h>
#endif

#endif
