/**
 * @file render/gpu_shader_cache.c
 * @brief Removal of the shader cache the OS keeps of the shaders of the webgpu backend.
 *
 * Metal keeps the compiled shaders of a process in com.apple.metal in the user cache folder,
 * or in the folder of the bundle identifier there when the process is a bundle.
 */

#include "gpu_shader_cache.h"
#include <flecs.h>

#if defined(__APPLE__) && !defined(__EMSCRIPTEN__)

#include "../posix.h"
#include <CoreFoundation/CoreFoundation.h>
#include <limits.h>

/** Name of the folder Metal keeps the shader cache in */
#define BOX_GPU_METAL_CACHE "com.apple.metal"

void box_gpu_shader_cache_clear(void)
{
    char cache[PATH_MAX], bundle_id[PATH_MAX];
    char *path = NULL;
    size_t len = confstr(_CS_DARWIN_USER_CACHE_DIR, cache, sizeof(cache));
    if (len < 2 || len > sizeof(cache)) {
        ecs_warn("cannot clear the Metal shader cache: the user cache folder is unknown");
        goto done;
    }

    const char *sep = cache[len - 2] == '/' ? "" : "/";
    CFBundleRef bundle = CFBundleGetMainBundle();
    CFStringRef id = bundle ? CFBundleGetIdentifier(bundle) : NULL;
    if (id && CFStringGetCString(id, bundle_id, sizeof(bundle_id), kCFStringEncodingUTF8)) {
        path = flecs_asprintf("%s%s%s/" BOX_GPU_METAL_CACHE, cache, sep, bundle_id);
    } else {
        path = flecs_asprintf("%s%s" BOX_GPU_METAL_CACHE, cache, sep);
    }

    ecs_trace("clearing the Metal shader cache %s", path);
    box_posix_rmtree(path, 0);
done:
    ecs_os_free(path);
}

#else

void box_gpu_shader_cache_clear(void)
{
    ecs_warn("cannot clear the shader cache: only the Metal shader cache of macOS is supported");
}

#endif
