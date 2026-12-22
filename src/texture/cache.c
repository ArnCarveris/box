/**
 * @file texture/cache.c
 * @brief Files that keep the images of the texture graphs next to the script files that declare
 * them, so a later load reads an image instead of compiling and evaluating its graph.
 *
 * The images of a script file live in texture_cache/<file> next to it, named by the hash of
 * everything their graph computes them from: a change of the script keeps the images of the
 * graphs it did not change, and the images no graph asks for after it are removed.
 *
 * The 8-bit formats are kept as PNG and GraphHdr as Radiance .hdr, which loses its alpha and
 * negative values; the float formats fit neither and keep their texels after a header.
 */

#include "texture.h"
#include "../render/render.h"
#include "../render/preprocess.h"
#include "../posix.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <stb_image_write.h>

#ifdef _WIN32
/* wingdi.h declares an AlphaBlend function, which is an enumerator of box/material.h */
#define NOGDI
#include <windows.h>
#else
#include <dirent.h>
#endif

/** Folder next to a script file that holds the folders of the images of its graphs */
#define BOX_TEXTURE_CACHE_FOLDER "texture_cache"

/** Extension of an image file of an 8-bit format */
#define BOX_TEXTURE_CACHE_PNG ".png"

/** Extension of an image file of GraphHdr */
#define BOX_TEXTURE_CACHE_HDR ".hdr"

/** Extension of an image file of a float format, its texels after a header */
#define BOX_TEXTURE_CACHE_RAW ".tex"

/** File in the folder of a script that holds the hash of its code */
#define BOX_TEXTURE_CACHE_HASH "hash"

/** First bytes of an image file, "BOXTGC" */
#define BOX_TEXTURE_CACHE_MAGIC (0x434754584f42ull)

/** Version of the image files and of the code generation of the graph stages: an image of
 * another version is not read */
#define BOX_TEXTURE_CACHE_VERSION (3u)

/** Compression level of the texels of an image file */
#define BOX_TEXTURE_CACHE_LEVEL (5)

/** Version of the CPU functions of the nodes of the graphs TextureGens are lowered to, whose
 * code the key of their images does not hash: an image of another version is not read */
#define BOX_TEXTURE_CACHE_CPU_VERSION (1u)

/** Shared code of the graph stages, BOX_RENDER_SHADER_TEXTURE_GRAPH */
#define BOX_TEXTURE_CACHE_PRELUDE "etc/shaders/texture_graph.wgsl"

/** Compress bytes into a zlib stream, from stb_image_write (render/capture.c).
 *
 * @param data The bytes
 * @param data_len Number of bytes
 * @param out_len Receives the bytes of the stream
 * @param quality Compression level
 * @return The stream allocated with malloc, NULL on failure
 */
unsigned char* stbi_zlib_compress(
    unsigned char *data,
    int data_len,
    int *out_len,
    int quality);

/** Header of an image file of a float format, followed by its texels compressed with zlib */
typedef struct box_texture_cache_header_t {
    uint64_t magic;     /**< BOX_TEXTURE_CACHE_MAGIC */
    uint32_t version;   /**< BOX_TEXTURE_CACHE_VERSION */
    uint32_t format;    /**< TextureGraphFormat of the image */
    uint32_t width;     /**< Width of the image */
    uint32_t height;    /**< Height of the image */
    uint64_t key;       /**< Hash of what the graph computes the image from */
    uint64_t size;      /**< Bytes of the texels */
    uint64_t packed;    /**< Bytes of the compressed texels after the header */
} box_texture_cache_header_t;

/** The folder of the images of the graphs of a script file */
typedef struct box_texture_cache_dir_t {
    char *path;         /**< The folder */
    uint64_t source;    /**< Hash of the code of the script when the folder was first used */
    ecs_map_t live;     /**< Hash of the path of each image file a graph asked for */
    int32_t requests;   /**< Number of image files asked for */
    int32_t seen;       /**< Value of requests when the folder was last looked at */
    bool prune;         /**< The code of the script changed since the folder was pruned */
} box_texture_cache_dir_t;

/** Bytes of a file that is encoded in memory */
typedef struct box_texture_cache_buf_t {
    uint8_t *data;      /**< The bytes */
    int32_t count;      /**< Bytes written */
    int32_t size;       /**< Bytes allocated */
} box_texture_cache_buf_t;

/** A read or a write of an image file on a worker */
typedef struct box_texture_cache_job_t {
    ecs_entity_t entity;        /**< The texture entity, 0 for a write */
    uint32_t serial;            /**< graph_serial of the graph the read is for */
    char *path;                 /**< The image file */
    box_texture_cache_header_t header; /**< What the file has to hold, the size of its texels
                                 *   included; a PNG or .hdr file holds only the texels */
    uint8_t *texels;            /**< Texels read, or to write */
} box_texture_cache_job_t;

int32_t box_texture_graph_texel_size(
    TextureGraphFormat format)
{
    return format == GraphSingle ? 1
        : format == GraphHdr ? 8
        : format == GraphFloat4 ? 16 : 4;
}

TextureReadbackFormat box_texture_graph_readback_format(
    TextureGraphFormat format)
{
    return format == GraphSingle ? ReadbackR8
        : format == GraphHdr ? ReadbackRGBA16Float
        : format == GraphFloat ? ReadbackR32Float
        : format == GraphFloat4 ? ReadbackRGBA32Float : ReadbackRGBA8;
}

/** Get the extension of the image file of a graph format.
 *
 * @param format The format
 * @return PNG for the 8-bit formats, .hdr for GraphHdr, the raw texels for the float formats
 */
static const char* box_texture_cache_ext(
    TextureGraphFormat format)
{
    return format == GraphHdr ? BOX_TEXTURE_CACHE_HDR
        : format == GraphFloat || format == GraphFloat4 ? BOX_TEXTURE_CACHE_RAW
        : BOX_TEXTURE_CACHE_PNG;
}

/** Check whether the images of the graphs of a world are kept in files: TextureGraphFiles is
 * enabled, or box_app_run runs the world without App.no_texture_cache.
 *
 * @param world The world or a stage
 * @return Whether they are kept
 */
static bool box_texture_cache_enabled(
    const ecs_world_t *world)
{
    const TextureGraphFiles *files = ecs_singleton_get(world, TextureGraphFiles);
    const App *app = ecs_singleton_get(world, App);
    const AppStatus *status = ecs_singleton_get(world, AppStatus);

    return (files && files->enabled) ||
        (app && status && status->running && !app->no_texture_cache);
}

/** Check whether the image of a compiled graph depends only on the graph: it samples no
 * texture and none of its nodes depends on time.
 *
 * @param t The registry
 * @param graph The graph
 * @return Whether its image can be kept
 */
static bool box_texture_cache_static(
    const box_textures_t *t,
    const box_texture_graph_t *graph)
{
    bool result = !graph->texture_count && graph->node_count > 0;
    int32_t i;
    for (i = 0; result && i < graph->node_count; i ++) {
        const box_texture_graph_node_t *node = &graph->nodes[i];
        const box_texture_node_kind_t *kind = box_texture_node_kind(t, node->kind);
        bool animated = kind && (kind->flags & BOX_TEXTURE_NODE_ANIMATED);
        if (animated && (kind->flags & BOX_TEXTURE_NODE_TIME_SCALE) && node->param_size >= 4) {
            float scale;
            ecs_os_memcpy(&scale, graph->params + node->params, ECS_SIZEOF(float));
            animated = scale != 0;
        }

        result = kind && !animated && !(kind->flags & BOX_TEXTURE_NODE_SAMPLES) &&
            node->texture < 0;
    }

    return result;
}

/** Hash a string with its terminator, an empty one for NULL.
 *
 * @param h The running hash
 * @param str The string
 * @return The hash
 */
static uint64_t box_texture_cache_hash_str(
    uint64_t h,
    const char *str)
{
    str = str ? str : "";

    return box_hash_bytes(h, str, ecs_os_strlen(str) + 1);
}

/** Get the hash of the shared code of the graph stages, preprocessing it on first use.
 *
 * @param t The registry
 * @return The hash, 0 when the code cannot be preprocessed
 */
static uint64_t box_texture_cache_prelude(
    box_textures_t *t)
{
    box_shader_output_t out;
    if (t->cache_prelude) {
        goto done;
    }

    if (!box_shader_preprocess(&(box_shader_desc_t){ .path = BOX_TEXTURE_CACHE_PRELUDE }, &out)) {
        t->cache_prelude = box_texture_cache_hash_str(BOX_HASH_SEED, out.code);
    }

    box_shader_output_fini(&out);
done:
    return t->cache_prelude;
}

/** Hash what a node kind contributes to the code of a graph: its function, its WGSL, none for a
 * kind with only a CPU function, and the layout of its parameters.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param h The running hash
 * @param kind The kind
 * @return The hash
 */
static uint64_t box_texture_cache_hash_kind(
    ecs_world_t *world,
    box_textures_t *t,
    uint64_t h,
    box_texture_node_kind_t *kind)
{
    h = box_texture_cache_hash_str(h, kind->function);
    h = box_texture_cache_hash_str(h, kind->source || kind->file
        ? box_texture_node_kind_source(world, t, kind) : NULL);
    h = box_hash_bytes(h, &kind->output, ECS_SIZEOF(kind->output));
    h = box_hash_bytes(h, &kind->flags, ECS_SIZEOF(kind->flags));
    h = box_hash_bytes(h, &kind->passes, ECS_SIZEOF(kind->passes));
    h = box_hash_bytes(h, &kind->input_count, ECS_SIZEOF(kind->input_count));
    h = box_hash_bytes(h, &kind->param_size, ECS_SIZEOF(kind->param_size));

    return box_hash_bytes(h, &kind->node_size, ECS_SIZEOF(kind->node_size));
}

/** Hash everything a static graph computes its image from: the version of the image files,
 * the shared code of the stages, the size, domain and format of the image, and per node the
 * code of its kind, its inputs and its parameters.
 *
 * @param world The world or a stage
 * @param t The registry
 * @param graph The graph
 * @return The key, 0 when it cannot be computed
 */
static uint64_t box_texture_cache_key(
    ecs_world_t *world,
    box_textures_t *t,
    const box_texture_graph_t *graph)
{
    uint32_t version = BOX_TEXTURE_CACHE_VERSION;
    uint64_t prelude = box_texture_cache_prelude(t), h = BOX_HASH_SEED;
    int32_t i;
    if (!prelude) {
        h = 0;
        goto done;
    }

    h = box_hash_bytes(h, &version, ECS_SIZEOF(version));
    h = box_hash_bytes(h, &prelude, ECS_SIZEOF(prelude));
    h = box_hash_bytes(h, &graph->width, ECS_SIZEOF(graph->width));
    h = box_hash_bytes(h, &graph->height, ECS_SIZEOF(graph->height));
    h = box_hash_bytes(h, &graph->domain, ECS_SIZEOF(graph->domain));
    h = box_hash_bytes(h, graph->region, ECS_SIZEOF(graph->region));
    h = box_hash_bytes(h, graph->origin, ECS_SIZEOF(graph->origin));
    h = box_hash_bytes(h, graph->spacing, ECS_SIZEOF(graph->spacing));
    h = box_hash_bytes(h, &graph->apron, ECS_SIZEOF(graph->apron));
    h = box_hash_bytes(h, &graph->format, ECS_SIZEOF(graph->format));
    h = box_hash_bytes(h, &graph->node_count, ECS_SIZEOF(graph->node_count));
    h = box_hash_bytes(h, &graph->param_size, ECS_SIZEOF(graph->param_size));
    if (graph->param_size) {
        h = box_hash_bytes(h, graph->params, graph->param_size);
    }

    for (i = 0; i < graph->node_count; i ++) {
        const box_texture_graph_node_t *node = &graph->nodes[i];
        h = box_texture_cache_hash_kind(world, t, h, box_texture_node_kind(t, node->kind));
        h = box_hash_bytes(h, &node->output, ECS_SIZEOF(node->output));
        h = box_hash_bytes(h, node->inputs, ECS_SIZEOF(node->inputs));
        h = box_hash_bytes(h, &node->params, ECS_SIZEOF(node->params));
        h = box_hash_bytes(h, &node->param_size, ECS_SIZEOF(node->param_size));
        h = box_hash_bytes(h, &node->window, ECS_SIZEOF(node->window));
        h = box_hash_bytes(h, &node->reach, ECS_SIZEOF(node->reach));
    }

    h = h ? h : 1;
done:
    return h;
}

/** Get the folder of the images of the graphs of a script file: texture_cache/<name> next to
 * it, its name without the .flecs extension.
 *
 * @param filename The script file
 * @return The folder, freed by the caller
 */
static char* box_texture_cache_folder(
    const char *filename)
{
    const char *name = filename, *ext, *p;
    int32_t len;
    for (p = filename; *p; p ++) {
        if (*p == '/' || *p == '\\') {
            name = p + 1;
        }
    }

    len = ecs_os_strlen(name);
    ext = len > 6 ? name + len - 6 : NULL;
    len -= ext && !ecs_os_strcmp(ext, ".flecs") ? 6 : 0;

    return flecs_asprintf("%.*s%s/%.*s", (int)(name - filename), filename,
        BOX_TEXTURE_CACHE_FOLDER, (int)len, name);
}

/** Create a folder and the folders above it that do not exist.
 *
 * @param path The folder
 * @return 0 when the folder exists, nonzero when it could not be created
 */
static int box_texture_cache_mkdir(
    const char *path)
{
    char *buf = ecs_os_strdup(path);
    struct stat st;
    char *p;
    int result = 0;
    for (p = buf + 1; *p; p ++) {
        if (*p != '/' && *p != '\\') {
            continue;
        }

        char sep = *p;
        *p = '\0';
        if (stat(buf, &st)) {
            mkdir(buf, 0755);
        }

        *p = sep;
    }

    if (stat(buf, &st)) {
        mkdir(buf, 0755);
    }

    result = stat(buf, &st) || !S_ISDIR(st.st_mode);
    ecs_os_free(buf);

    return result;
}

/** Write a file through a temporary file in its folder that is renamed to it, so a reader never
 * sees a partial file.
 *
 * @param path The file
 * @param head Bytes to write first
 * @param head_size Number of bytes of head
 * @param body Bytes to write after head, may be NULL
 * @param body_size Number of bytes of body
 * @return 0 on success, nonzero otherwise
 */
static int box_texture_cache_write_file(
    const char *path,
    const void *head,
    size_t head_size,
    const void *body,
    size_t body_size)
{
    char *tmp = flecs_asprintf("%s.%d.tmp", path, (int)getpid());
    FILE *f = fopen(tmp, "wb");
    int result = -1;
    if (!f) {
        goto done;
    }

    bool ok = fwrite(head, 1, head_size, f) == head_size &&
        (!body_size || fwrite(body, 1, body_size, f) == body_size);
    ok = !fclose(f) && ok;
    if (!ok || rename(tmp, path)) {
        remove(tmp);
        goto done;
    }

    result = 0;
done:
    ecs_os_free(tmp);

    return result;
}

/** Check whether a file name ends with the extension of an image file.
 *
 * @param name The file name
 * @return Whether it is an image file
 */
static bool box_texture_cache_is_image(
    const char *name)
{
    static const char *exts[] = {
        BOX_TEXTURE_CACHE_PNG, BOX_TEXTURE_CACHE_HDR, BOX_TEXTURE_CACHE_RAW
    };
    int32_t i, len = ecs_os_strlen(name);
    bool result = false;
    for (i = 0; !result && i < 3; i ++) {
        int32_t ext = ecs_os_strlen(exts[i]);
        result = len > ext && !ecs_os_strcmp(name + len - ext, exts[i]);
    }

    return result;
}

/** Get the hash of the code of the script a folder was last pruned for.
 *
 * @param path The folder
 * @return The hash, 0 when the folder has none
 */
static uint64_t box_texture_cache_stored(
    const char *path)
{
    char *file = flecs_asprintf("%s/%s", path, BOX_TEXTURE_CACHE_HASH);
    char *stored = box_file_read(file, 64, NULL);
    uint64_t result = stored ? strtoull(stored, NULL, 16) : 0;
    ecs_os_free(stored);
    ecs_os_free(file);

    return result;
}

/** Get the hash that identifies an image file in the files a folder is asked for.
 *
 * @param file The path of the file
 * @return The hash
 */
static uint64_t box_texture_cache_live_key(
    const char *file)
{
    return box_texture_cache_hash_str(BOX_HASH_SEED, file);
}

/** Remove the image files of a folder that no graph asked for, leaving any other file, and
 * store the hash of the code of the script the folder was pruned for.
 *
 * @param dir The folder
 */
static void box_texture_cache_prune(
    box_texture_cache_dir_t *dir)
{
    const char *path = dir->path;
    char hex[17], *hash;
    int32_t removed = 0;
#ifdef _WIN32
    WIN32_FIND_DATAA entry;
    char *pattern = flecs_asprintf("%s/*", path);
    HANDLE find = FindFirstFileA(pattern, &entry);
    ecs_os_free(pattern);
    if (find == INVALID_HANDLE_VALUE) {
        goto done;
    }

    do {
        if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            box_texture_cache_is_image(entry.cFileName))
        {
            char *file = flecs_asprintf("%s/%s", path, entry.cFileName);
            if (!ecs_map_get(&dir->live, box_texture_cache_live_key(file))) {
                removed += !remove(file);
            }

            ecs_os_free(file);
        }
    } while (FindNextFileA(find, &entry));

    FindClose(find);
#else
    DIR *d = opendir(path);
    struct dirent *entry;
    if (!d) {
        goto done;
    }

    while ((entry = readdir(d))) {
        if (box_texture_cache_is_image(entry->d_name)) {
            char *file = flecs_asprintf("%s/%s", path, entry->d_name);
            if (!ecs_map_get(&dir->live, box_texture_cache_live_key(file))) {
                removed += !remove(file);
            }

            ecs_os_free(file);
        }
    }

    closedir(d);
#endif
done:
    hash = flecs_asprintf("%s/%s", path, BOX_TEXTURE_CACHE_HASH);
    ecs_os_snprintf(hex, ECS_SIZEOF(hex), "%016llx", (unsigned long long)dir->source);
    if (box_texture_cache_mkdir(path) || box_texture_cache_write_file(hash, hex, 16, NULL, 0)) {
        ecs_dbg("texture cache '%s': cannot write the hash of the script", path);
    }

    ecs_os_free(hash);

    if (removed) {
        ecs_trace("texture cache '%s': removed %d image(s) no graph uses", path, removed);
    }

    dir->prune = false;
}

/** Get the folder of the images of the graphs of a script, noting the first time that the code
 * of the script is not the code the folder was pruned for.
 *
 * @param t The registry
 * @param script The script entity
 * @param filename Its file
 * @param source Hash of its code
 * @return The folder
 */
static box_texture_cache_dir_t* box_texture_cache_dir(
    box_textures_t *t,
    ecs_entity_t script,
    const char *filename,
    uint64_t source)
{
    box_texture_cache_dir_t *dir = ecs_map_get_deref(&t->cache_dirs, box_texture_cache_dir_t,
        script);
    if (!dir) {
        dir = ecs_os_calloc_t(box_texture_cache_dir_t);
        dir->path = box_texture_cache_folder(filename);
        dir->source = source;
        dir->prune = box_texture_cache_stored(dir->path) != source;
        ecs_map_init(&dir->live, NULL);
        ecs_map_insert_ptr(&t->cache_dirs, script, dir);
    }

    return dir;
}

/** Note that a graph asked for an image file, so it is not pruned.
 *
 * @param dir The folder
 * @param file The path of the image file
 */
static void box_texture_cache_request(
    box_texture_cache_dir_t *dir,
    const char *file)
{
    ecs_map_ensure(&dir->live, box_texture_cache_live_key(file))[0] = 1;
    dir->requests ++;
}

/** Free a job of an image file.
 *
 * @param ctx The job
 */
static void box_texture_cache_job_free(
    void *ctx)
{
    box_texture_cache_job_t *job = ctx;
    ecs_os_free(job->path);
    ecs_os_free(job->texels);
    ecs_os_free(job);
}

/** Read the texels of an image of a float format from the bytes of its file, when its header
 * matches the image the job expects.
 *
 * @param job The job, receives the texels
 * @param data The bytes of the file
 * @param size Bytes of the file
 */
static void box_texture_cache_read_raw(
    box_texture_cache_job_t *job,
    const uint8_t *data,
    int64_t size)
{
    const box_texture_cache_header_t *want = &job->header, *have;
    if (size < (int64_t)sizeof(box_texture_cache_header_t)) {
        goto done;
    }

    have = (const box_texture_cache_header_t*)data;
    if (have->magic != want->magic || have->version != want->version ||
        have->format != want->format || have->width != want->width ||
        have->height != want->height || have->key != want->key ||
        have->size != want->size ||
        have->packed != (uint64_t)size - sizeof(box_texture_cache_header_t) ||
        have->size > INT32_MAX || have->packed > INT32_MAX)
    {
        goto done;
    }

    job->texels = ecs_os_malloc((ecs_size_t)want->size);
    if (!box_texture_inflate(data + sizeof(box_texture_cache_header_t), (int32_t)have->packed,
        job->texels, (int32_t)want->size))
    {
        ecs_os_free(job->texels);
        job->texels = NULL;
    }

done:
    return;
}

/** Decode the texels of a PNG or .hdr image from the bytes of its file, when it has the size the
 * job expects; the floats of a .hdr become the half floats of GraphHdr, with an alpha of 1.
 *
 * @param job The job, receives the texels
 * @param data The bytes of the file
 * @param size Bytes of the file
 */
static void box_texture_cache_read_image(
    box_texture_cache_job_t *job,
    const uint8_t *data,
    int64_t size)
{
    const box_texture_cache_header_t *want = &job->header;
    bool hdr = want->format == GraphHdr;
    int32_t i, count, w = 0, h = 0, channels = want->format == GraphSingle ? 1 : 4;
    void *texels = size <= INT32_MAX
        ? box_texture_decode_memory(data, (int32_t)size, channels, hdr, &w, &h) : NULL;
    if (!texels || (uint32_t)w != want->width || (uint32_t)h != want->height) {
        goto done;
    }

    if (!hdr) {
        job->texels = texels;
        texels = NULL;
        goto done;
    }

    count = w * h * 4;
    uint16_t *half = ecs_os_malloc_n(uint16_t, count);
    const float *value = texels;
    for (i = 0; i < count; i ++) {
        half[i] = box_float_to_half(value[i]);
    }

    job->texels = (uint8_t*)half;
done:
    ecs_os_free(texels);
}

/** Read the image of a graph from its file on a worker: the texels when the file holds the image
 * the job expects, else none.
 *
 * @param ctx The job
 */
static void box_texture_cache_read(
    void *ctx)
{
    box_texture_cache_job_t *job = ctx;
    int64_t size = 0;
    uint8_t *data = box_file_read(job->path, 0, &size);
    if (!data) {
        goto done;
    }

    if (!strcmp(box_texture_cache_ext((TextureGraphFormat)job->header.format),
        BOX_TEXTURE_CACHE_RAW))
    {
        box_texture_cache_read_raw(job, data, size);
    } else {
        box_texture_cache_read_image(job, data, size);
    }

done:
    ecs_os_free(data);
}

/** Give a texture the image of its graph that was read from its file, or send its graph to the
 * backend when the file did not have it, unless the texture took another graph since.
 *
 * @param world The world
 * @param ctx The job
 */
static void box_texture_cache_read_complete(
    ecs_world_t *world,
    void *ctx)
{
    box_texture_cache_job_t *job = ctx;
    box_textures_t *t = box_textures_get(world);
    box_texture_t *tex = box_texture_entry(t, job->entity);
    if (!tex || !tex->graph || !tex->cache || tex->graph_serial != job->serial) {
        goto done;
    }

    if (!job->texels) {
        ecs_dbg("texture cache: no image for '%s', evaluating its graph", job->path);
        tex->cache->write = true;
        box_texture_graph_queue(t, tex);
        goto done;
    }

    tex->graph_cached = true;
    tex->graph_pending = false;
    box_texture_accept(world, t, tex, job->texels, tex->graph->width, tex->graph->height,
        tex->graph->format == GraphSingle);
    job->texels = NULL;
done:
    return;
}

/** Append bytes that stb_image_write encodes to a file in memory.
 *
 * @param ctx The box_texture_cache_buf_t
 * @param data The bytes
 * @param size Number of bytes
 */
static void box_texture_cache_append(
    void *ctx,
    void *data,
    int size)
{
    box_texture_cache_buf_t *buf = ctx;
    if (buf->count + size > buf->size) {
        buf->size = (buf->count + size) * 2;
        buf->data = ecs_os_realloc(buf->data, buf->size);
    }

    ecs_os_memcpy(buf->data + buf->count, data, size);
    buf->count += size;
}

/** Encode the image of a job as the file of its format: a PNG of its bytes, a .hdr of its half
 * floats, or the header and the compressed texels of a float format.
 *
 * @param job The job
 * @param buf Receives the bytes of the file
 * @return Whether the image was encoded
 */
static bool box_texture_cache_encode(
    box_texture_cache_job_t *job,
    box_texture_cache_buf_t *buf)
{
    box_texture_cache_header_t header = job->header;
    TextureGraphFormat format = (TextureGraphFormat)header.format;
    int w = (int)header.width, h = (int)header.height, i, count = w * h * 4, packed = 0;
    bool result = false;
    if (format == GraphHdr) {
        float *value = ecs_os_malloc_n(float, count);
        const uint16_t *half = (const uint16_t*)job->texels;
        for (i = 0; i < count; i ++) {
            value[i] = box_half_to_float(half[i]);
        }

        result = stbi_write_hdr_to_func(box_texture_cache_append, buf, w, h, 4, value) != 0;
        ecs_os_free(value);
    } else if (strcmp(box_texture_cache_ext(format), BOX_TEXTURE_CACHE_RAW)) {
        int channels = format == GraphSingle ? 1 : 4;
        result = stbi_write_png_to_func(box_texture_cache_append, buf, w, h, channels,
            job->texels, w * channels) != 0;
    } else {
        unsigned char *data = stbi_zlib_compress(job->texels, (int)header.size, &packed,
            BOX_TEXTURE_CACHE_LEVEL);
        header.packed = (uint64_t)packed;
        result = data != NULL;
        if (result) {
            box_texture_cache_append(buf, &header, (int)sizeof(header));
            box_texture_cache_append(buf, data, packed);
        }

        free(data);
    }

    return result;
}

/** Write the image of a graph to its file on a worker.
 *
 * @param ctx The job
 */
static void box_texture_cache_write(
    void *ctx)
{
    box_texture_cache_job_t *job = ctx;
    box_texture_cache_buf_t buf = {0};
    char *dir = ecs_os_strdup(job->path);
    char *sep = strrchr(dir, '/');
    if (sep) {
        *sep = '\0';
    }

    if (!box_texture_cache_encode(job, &buf) || box_texture_cache_mkdir(dir) ||
        box_texture_cache_write_file(job->path, buf.data, (size_t)buf.count, NULL, 0))
    {
        ecs_dbg("texture cache: cannot write '%s'", job->path);
    }

    ecs_os_free(buf.data);
    ecs_os_free(dir);
}

bool box_texture_cache_load(
    ecs_world_t *world,
    box_textures_t *t,
    box_texture_t *tex)
{
    const box_texture_graph_t *graph = tex->graph;
    const ecs_world_t *real = ecs_get_world(world);
    ecs_entity_t script = 0;
    const EcsScript *s = NULL;
    box_texture_cache_dir_t *dir;
    uint64_t key;
    bool result = false;
    box_texture_cache_free(tex->cache);
    tex->cache = NULL;
    if (!box_texture_cache_enabled(world) || !box_texture_cache_static(t, graph)) {
        goto done;
    }

    script = ecs_script_entity_owner(real, tex->entity);
    s = script ? ecs_get(real, script, EcsScript) : NULL;
    if (!s || !s->filename || !s->code) {
        goto done;
    }

    key = box_texture_cache_key(world, t, graph);
    if (!key) {
        goto done;
    }

    dir = box_texture_cache_dir(t, script, s->filename,
        box_texture_cache_hash_str(BOX_HASH_SEED, s->code));
    tex->cache = ecs_os_calloc_t(box_texture_cache_entry_t);
    tex->cache->path = flecs_asprintf("%s/%016llx%s", dir->path, (unsigned long long)key,
        box_texture_cache_ext(graph->format));
    tex->cache->key = key;
    box_texture_cache_request(dir, tex->cache->path);

    const App *app = ecs_singleton_get(real, App);
    struct stat st;
    if (app && app->headless && !app->async_loads && stat(tex->cache->path, &st)) {
        tex->cache->write = true;
        goto done;
    }

    box_texture_cache_job_t *job = ecs_os_calloc_t(box_texture_cache_job_t);
    job->entity = tex->entity;
    job->serial = tex->graph_serial;
    job->path = ecs_os_strdup(tex->cache->path);
    job->header = (box_texture_cache_header_t){
        .magic = BOX_TEXTURE_CACHE_MAGIC,
        .version = BOX_TEXTURE_CACHE_VERSION,
        .format = (uint32_t)graph->format,
        .width = (uint32_t)graph->width,
        .height = (uint32_t)graph->height,
        .key = key,
        .size = (uint64_t)graph->width * (uint64_t)graph->height *
            (uint64_t)box_texture_graph_texel_size(graph->format)
    };
    result = !box_job_submit(world, &(box_job_desc_t){
        .work = box_texture_cache_read,
        .complete = box_texture_cache_read_complete,
        .ctx_free = box_texture_cache_job_free,
        .ctx = job,
        .group = t->loads,
        .entity = tex->entity
    });
    if (!result) {
        box_texture_cache_job_free(job);
        tex->cache->write = true;
    }

done:
    return result;
}

void box_texture_cache_store(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t texture,
    uint32_t ticket,
    void **texels,
    int32_t width,
    int32_t height,
    TextureReadbackFormat format)
{
    box_texture_t *tex = box_texture_entry(t, texture);
    box_texture_cache_entry_t *entry = tex ? tex->cache : NULL;
    const box_texture_graph_t *graph = tex ? tex->graph : NULL;
    uint64_t written;
    if (!entry || !graph || entry->ticket != ticket) {
        goto done;
    }

    entry->ticket = 0;
    written = box_texture_cache_hash_str(BOX_HASH_SEED, entry->path);
    if (!*texels || width != graph->width || height != graph->height ||
        format != box_texture_graph_readback_format(graph->format) ||
        ecs_map_get(&t->cache_written, written))
    {
        goto done;
    }

    ecs_map_insert(&t->cache_written, written, 1);
    box_texture_cache_job_t *job = ecs_os_calloc_t(box_texture_cache_job_t);
    job->path = ecs_os_strdup(entry->path);
    job->texels = *texels;
    job->header = (box_texture_cache_header_t){
        .magic = BOX_TEXTURE_CACHE_MAGIC,
        .version = BOX_TEXTURE_CACHE_VERSION,
        .format = (uint32_t)graph->format,
        .width = (uint32_t)width,
        .height = (uint32_t)height,
        .key = entry->key,
        .size = (uint64_t)width * (uint64_t)height *
            (uint64_t)box_texture_graph_texel_size(graph->format)
    };
    *texels = NULL;
    if (box_job_submit(world, &(box_job_desc_t){
        .work = box_texture_cache_write,
        .ctx_free = box_texture_cache_job_free,
        .ctx = job,
        .group = t->cache_writes
    })) {
        box_texture_cache_job_free(job);
    }

done:
    return;
}

void box_texture_cache_gen_files(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t field,
    box_texture_job_t *job)
{
    const ecs_world_t *real = ecs_get_world(world);
    ecs_entity_t script = 0;
    const EcsScript *s = NULL;
    box_texture_cache_dir_t *dir;
    uint32_t version = BOX_TEXTURE_CACHE_CPU_VERSION;
    uint64_t key;
    int32_t i;
    if (!box_texture_cache_enabled(world) || !box_texture_cache_static(t, job->graph)) {
        goto done;
    }

    script = ecs_script_entity_owner(real, field);
    s = script ? ecs_get(real, script, EcsScript) : NULL;
    if (!s || !s->filename || !s->code) {
        goto done;
    }

    key = box_texture_cache_key(world, t, job->graph);
    if (!key) {
        goto done;
    }

    key = box_hash_bytes(key, &version, ECS_SIZEOF(version));
    dir = box_texture_cache_dir(t, script, s->filename,
        box_texture_cache_hash_str(BOX_HASH_SEED, s->code));
    job->cache = ecs_os_calloc_n(char*, job->output_count);
    for (i = 0; i < job->output_count; i ++) {
        const box_texture_cpu_output_t *output = &job->outputs[i];
        uint64_t h = box_hash_bytes(key, &output->node, ECS_SIZEOF(output->node));
        h = box_hash_bytes(h, &output->format, ECS_SIZEOF(output->format));
        job->cache[i] = flecs_asprintf("%s/%016llx%s", dir->path, (unsigned long long)h,
            box_texture_cache_ext(output->format));
        box_texture_cache_request(dir, job->cache[i]);
    }

done:
    return;
}

bool box_texture_cache_gen_read(
    box_texture_job_t *job)
{
    int32_t i, j;
    bool result = job->cache != NULL;
    for (i = 0; result && i < job->output_count; i ++) {
        box_texture_cache_job_t read = {
            .path = job->cache[i],
            .header = {
                .format = (uint32_t)job->outputs[i].format,
                .width = (uint32_t)job->graph->width,
                .height = (uint32_t)job->graph->height
            }
        };
        box_texture_cache_read(&read);
        job->outputs[i].pixels = read.texels;
        result = read.texels != NULL;
    }

    if (!result) {
        for (j = 0; j < i; j ++) {
            ecs_os_free(job->outputs[j].pixels);
            job->outputs[j].pixels = NULL;
        }
    }

    return result;
}

void box_texture_cache_gen_store(
    ecs_world_t *world,
    box_textures_t *t,
    const box_texture_job_t *job)
{
    int32_t i;
    for (i = 0; job->cache && !job->cached && !job->error && i < job->output_count; i ++) {
        const box_texture_cpu_output_t *output = &job->outputs[i];
        int32_t width = job->graph->width, height = job->graph->height;
        uint64_t size = (uint64_t)width * (uint64_t)height *
            (uint64_t)box_texture_graph_texel_size(output->format);
        uint64_t written = box_texture_cache_hash_str(BOX_HASH_SEED, job->cache[i]);
        if (!output->pixels || ecs_map_get(&t->cache_written, written)) {
            continue;
        }

        ecs_map_insert(&t->cache_written, written, 1);
        box_texture_cache_job_t *write = ecs_os_calloc_t(box_texture_cache_job_t);
        write->path = ecs_os_strdup(job->cache[i]);
        write->texels = ecs_os_memdup(output->pixels, (ecs_size_t)size);
        write->header = (box_texture_cache_header_t){
            .magic = BOX_TEXTURE_CACHE_MAGIC,
            .version = BOX_TEXTURE_CACHE_VERSION,
            .format = (uint32_t)output->format,
            .width = (uint32_t)width,
            .height = (uint32_t)height,
            .size = size
        };
        if (box_job_submit(world, &(box_job_desc_t){
            .work = box_texture_cache_write,
            .ctx_free = box_texture_cache_job_free,
            .ctx = write,
            .group = t->cache_writes
        })) {
            box_texture_cache_job_free(write);
        }
    }
}

void box_texture_cache_free(
    box_texture_cache_entry_t *entry)
{
    if (entry) {
        ecs_os_free(entry->path);
        ecs_os_free(entry);
    }
}

void box_texture_caches_init(
    box_textures_t *t)
{
    ecs_map_init(&t->cache_dirs, NULL);
    ecs_map_init(&t->cache_written, NULL);
}

void box_texture_caches_fini(
    box_textures_t *t)
{
    ecs_map_iter_t it = ecs_map_iter(&t->cache_dirs);
    while (ecs_map_next(&it)) {
        box_texture_cache_dir_t *dir = ecs_map_ptr(&it);
        ecs_map_fini(&dir->live);
        ecs_os_free(dir->path);
        ecs_os_free(dir);
    }

    ecs_map_fini(&t->cache_dirs);
    ecs_map_fini(&t->cache_written);
}

void box_texture_caches_update(
    box_textures_t *t)
{
    ecs_map_iter_t it = ecs_map_iter(&t->cache_dirs);
    while (ecs_map_next(&it)) {
        box_texture_cache_dir_t *dir = ecs_map_ptr(&it);
        if (!dir->prune) {
            continue;
        }

        if (dir->requests != dir->seen || ecs_map_count(&t->gen_dirty)) {
            dir->seen = dir->requests;
            continue;
        }

        box_texture_cache_prune(dir);
    }
}
