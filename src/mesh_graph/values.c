/**
 * @file mesh_graph/values.c
 * @brief Values that flow between the nodes of mesh graphs: arrays, hashes, randomness, noise
 * and the frames of curves.
 */

#include "mesh_graph.h"
#include <math.h>

/** Multiplier of the 64 bit hash of the values */
#define BOX_MG_HASH_MUL (0x9E3779B97F4A7C15ull)

/** Prime of the FNV-1a step of the hash */
#define BOX_MG_HASH_PRIME (1099511628211ull)

/** Header of a column of a value, before its elements */
typedef struct box_mg_column_t {
    int32_t refs;                /**< Values that hold the column, changed atomically */
    int32_t align;               /**< Unused, keeps the elements 16 byte aligned */
    int64_t bytes;               /**< Bytes of the elements */
} box_mg_column_t;

/** Get the header of a column.
 *
 * @param column The elements of the column
 * @return The header
 */
static box_mg_column_t* box_mg_column_header(
    const void *column)
{
    return (box_mg_column_t*)ECS_CONST_CAST(void*, column) - 1;
}

/** Allocate a column with one reference.
 *
 * @param bytes Bytes of the elements
 * @return The elements, not initialized
 */
static void* box_mg_column_alloc(
    int64_t bytes)
{
    box_mg_column_t *header = ecs_os_malloc(ECS_SIZEOF(box_mg_column_t) + (ecs_size_t)bytes);
    header->refs = 1;
    header->bytes = bytes;

    return header + 1;
}

/** Drop a reference to a column, freeing it with the last.
 *
 * @param column The column, NULL is ignored
 */
static void box_mg_column_release(
    void *column)
{
    if (column && !ecs_os_adec(&box_mg_column_header(column)->refs)) {
        ecs_os_free(box_mg_column_header(column));
    }
}

/** Take a reference to a column.
 *
 * @param column The column, NULL is ignored
 * @return The column
 */
static void* box_mg_column_share(
    void *column)
{
    if (column) {
        ecs_os_ainc(&box_mg_column_header(column)->refs);
    }

    return column;
}

void* box_mg_column_unique(
    void *column)
{
    void *result = column;
    const box_mg_column_t *header = column ? box_mg_column_header(column) : NULL;
    if (header && header->refs > 1) {
        result = box_mg_column_alloc(header->bytes);
        ecs_os_memcpy(result, column, (ecs_size_t)header->bytes);
        box_mg_column_release(column);
    }

    return result;
}

/** Bytes of a column divided over the values that hold it.
 *
 * @param column The column, NULL for none
 * @return The share of the bytes of the column
 */
static int64_t box_mg_column_bytes(
    const void *column)
{
    const box_mg_column_t *header = column ? box_mg_column_header(column) : NULL;
    int32_t refs = header ? header->refs : 1;

    return header ? header->bytes / (refs > 0 ? refs : 1) : 0;
}

box_mg_value_t* box_mg_value_new(
    MeshValueType type)
{
    box_mg_value_t *result = ecs_os_calloc_t(box_mg_value_t);
    result->type = type;
    result->refs = 1;

    return result;
}

box_mg_value_t* box_mg_value_keep(
    box_mg_value_t *value)
{
    if (value) {
        value->refs ++;
    }

    return value;
}

/** Free the arrays of attributes.
 *
 * @param attrs The attributes
 * @param count Receives 0
 */
static void box_mg_attrs_fini(
    box_mg_attr_t *attrs,
    int32_t *count)
{
    int32_t i;
    for (i = 0; i < *count; i ++) {
        box_mg_column_release(attrs[i].values);
    }

    ecs_os_memset(attrs, 0, ECS_SIZEOF(box_mg_attr_t) * BOX_MESH_ATTRS);
    *count = 0;
}

void box_mg_value_clear(
    box_mg_value_t *value)
{
    box_mg_mesh_t *m = &value->mesh;
    box_mg_curves_t *c = &value->curves;
    box_mg_points_t *p = &value->points;
    if (value->type == MeshValueMesh) {
        box_mg_column_release(m->positions);
        box_mg_column_release(m->normals);
        box_mg_column_release(m->uvs);
        box_mg_column_release(m->indices);
        box_mg_attrs_fini(m->attrs, &m->attr_count);
        ecs_os_memset_t(m, 0, box_mg_mesh_t);
    } else if (value->type == MeshValueCurves) {
        box_mg_column_release(c->offsets);
        box_mg_column_release(c->parents);
        box_mg_column_release(c->positions);
        box_mg_column_release(c->radii);
        box_mg_column_release(c->tangents);
        box_mg_column_release(c->normals);
        box_mg_attrs_fini(c->attrs, &c->attr_count);
        ecs_os_memset_t(c, 0, box_mg_curves_t);
    } else if (value->type == MeshValuePoints) {
        box_mg_column_release(p->positions);
        box_mg_column_release(p->rotations);
        box_mg_column_release(p->scales);
        box_mg_attrs_fini(p->attrs, &p->attr_count);
        ecs_os_memset_t(p, 0, box_mg_points_t);
    }
}

void box_mg_value_release(
    box_mg_value_t *value)
{
    if (value && !-- value->refs) {
        box_mg_value_clear(value);
        ecs_os_free(value);
    }
}

/** Resize a column, zeroing the new elements. A column other values hold is copied, so the
 * value owns the column it writes.
 *
 * @param ptr The column, NULL for none
 * @param size Bytes of an element
 * @param from Elements it has
 * @param to Elements it gets
 * @return The column, NULL for 0 elements
 */
static void* box_mg_array(
    void *ptr,
    ecs_size_t size,
    int32_t from,
    int32_t to)
{
    void *result = NULL;
    int64_t bytes = (int64_t)size * to;
    if (to <= 0) {
        box_mg_column_release(ptr);
    } else if (ptr && box_mg_column_header(ptr)->refs == 1) {
        box_mg_column_t *header = ecs_os_realloc(box_mg_column_header(ptr),
            ECS_SIZEOF(box_mg_column_t) + (ecs_size_t)bytes);
        header->bytes = bytes;
        result = header + 1;
    } else {
        result = box_mg_column_alloc(bytes);
        if (ptr) {
            ecs_os_memcpy(result, ptr, size * (from < to ? from : to));
        }

        box_mg_column_release(ptr);
    }

    if (result && to > from) {
        ecs_os_memset(ECS_ELEM(result, size, from), 0, size * (to - from));
    }

    return result;
}

/** Resize the arrays of attributes.
 *
 * @param attrs The attributes
 * @param count Number of attributes
 * @param from Elements they have
 * @param to Elements they get
 */
static void box_mg_attrs_resize(
    box_mg_attr_t *attrs,
    int32_t count,
    int32_t from,
    int32_t to)
{
    int32_t i;
    for (i = 0; i < count; i ++) {
        attrs[i].values = box_mg_array(attrs[i].values, ECS_SIZEOF(float), from, to);
    }
}

void box_mg_mesh_resize(
    box_mg_mesh_t *mesh,
    int32_t vertices,
    int32_t indices)
{
    int32_t from = mesh->vertex_count;
    mesh->positions = box_mg_array(mesh->positions, ECS_SIZEOF(vec3), from, vertices);
    mesh->normals = box_mg_array(mesh->normals, ECS_SIZEOF(vec3), from, vertices);
    mesh->uvs = box_mg_array(mesh->uvs, ECS_SIZEOF(vec2), from, vertices);
    mesh->indices = box_mg_array(mesh->indices, ECS_SIZEOF(uint32_t), mesh->index_count,
        indices);
    box_mg_attrs_resize(mesh->attrs, mesh->attr_count, from, vertices);
    mesh->vertex_count = vertices;
    mesh->index_count = indices;
}

void box_mg_curves_resize(
    box_mg_curves_t *curves,
    int32_t curve_count,
    int32_t point_count)
{
    int32_t from = curves->point_count, i;
    int32_t old = curves->offsets ? curves->curve_count + 1 : 0;
    curves->offsets = box_mg_array(curves->offsets, ECS_SIZEOF(int32_t), old, curve_count + 1);
    curves->parents = box_mg_array(curves->parents, ECS_SIZEOF(int32_t), curves->curve_count,
        curve_count);
    for (i = curves->curve_count; i < curve_count; i ++) {
        curves->parents[i] = -1;
    }

    curves->positions = box_mg_array(curves->positions, ECS_SIZEOF(vec3), from, point_count);
    curves->radii = box_mg_array(curves->radii, ECS_SIZEOF(float), from, point_count);
    curves->tangents = box_mg_array(curves->tangents, ECS_SIZEOF(vec3), from, point_count);
    curves->normals = box_mg_array(curves->normals, ECS_SIZEOF(vec3), from, point_count);
    box_mg_attrs_resize(curves->attrs, curves->attr_count, from, point_count);
    curves->curve_count = curve_count;
    curves->point_count = point_count;
}

void box_mg_points_resize(
    box_mg_points_t *points,
    int32_t count)
{
    int32_t from = points->count, i;
    points->positions = box_mg_array(points->positions, ECS_SIZEOF(vec3), from, count);
    points->rotations = box_mg_array(points->rotations, ECS_SIZEOF(versor), from, count);
    points->scales = box_mg_array(points->scales, ECS_SIZEOF(vec3), from, count);
    box_mg_attrs_resize(points->attrs, points->attr_count, from, count);
    for (i = from; i < count; i ++) {
        glm_quat_identity(points->rotations[i]);
        glm_vec3_one(points->scales[i]);
    }

    points->count = count;
}

float* box_mg_attr_find(
    const box_mg_attr_t *attrs,
    int32_t count,
    const char *name)
{
    float *result = NULL;
    int32_t i;
    for (i = 0; i < count && !result; i ++) {
        if (!strncmp(attrs[i].name, name, BOX_MESH_ATTR_NAME - 1)) {
            result = attrs[i].values;
        }
    }

    return result;
}

float* box_mg_attr_add(
    box_mg_attr_t *attrs,
    int32_t *count,
    const char *name,
    int32_t elements)
{
    float *result = NULL;
    int32_t i;
    for (i = 0; i < *count && !result; i ++) {
        if (!strncmp(attrs[i].name, name, BOX_MESH_ATTR_NAME - 1)) {
            attrs[i].values = box_mg_column_unique(attrs[i].values);
            result = attrs[i].values;
        }
    }

    if (!result && *count < BOX_MESH_ATTRS) {
        box_mg_attr_t *attr = &attrs[(*count) ++];
        ecs_os_memset_t(attr, 0, box_mg_attr_t);
        ecs_os_strncpy(attr->name, name, BOX_MESH_ATTR_NAME - 1);
        if (elements > 0) {
            attr->values = box_mg_column_alloc((int64_t)elements * ECS_SIZEOF(float));
            ecs_os_memset_n(attr->values, 0, float, elements);
        }

        result = attr->values;
    }

    return result;
}

/** Names of the data channels */
static const char *box_mg_data_names[16] = {
    BOX_MESH_DATA_ATTR "0", BOX_MESH_DATA_ATTR "1", BOX_MESH_DATA_ATTR "2",
    BOX_MESH_DATA_ATTR "3", BOX_MESH_DATA_ATTR "4", BOX_MESH_DATA_ATTR "5",
    BOX_MESH_DATA_ATTR "6", BOX_MESH_DATA_ATTR "7", BOX_MESH_DATA_ATTR "8",
    BOX_MESH_DATA_ATTR "9", BOX_MESH_DATA_ATTR "10", BOX_MESH_DATA_ATTR "11",
    BOX_MESH_DATA_ATTR "12", BOX_MESH_DATA_ATTR "13", BOX_MESH_DATA_ATTR "14",
    BOX_MESH_DATA_ATTR "15"
};

void box_mg_attrs_map(
    const box_mg_attr_t *dst,
    int32_t dst_count,
    const box_mg_attr_t *src,
    int32_t src_count,
    float **out)
{
    int32_t a;
    for (a = 0; a < src_count; a ++) {
        out[a] = box_mg_attr_find(dst, dst_count, src[a].name);
    }
}

void box_mg_data_find(
    const box_mg_attr_t *attrs,
    int32_t count,
    float **data)
{
    int32_t k;
    for (k = 0; k < 16; k ++) {
        data[k] = box_mg_attr_find(attrs, count, box_mg_data_names[k]);
    }
}

void box_mg_mesh_data_add(
    box_mg_mesh_t *m,
    int32_t first,
    int32_t count,
    float **data)
{
    int32_t k;
    for (k = first; k < first + count && k < 16; k ++) {
        box_mg_attr_add(m->attrs, &m->attr_count, box_mg_data_names[k], m->vertex_count);
    }

    box_mg_data_find(m->attrs, m->attr_count, data);
}

void box_mg_mesh_data_unique(
    box_mg_mesh_t *m,
    int32_t first,
    int32_t count,
    float **data)
{
    int32_t k;
    for (k = first; k < first + count && k < 16; k ++) {
        if (box_mg_attr_find(m->attrs, m->attr_count, box_mg_data_names[k])) {
            box_mg_attr_add(m->attrs, &m->attr_count, box_mg_data_names[k], m->vertex_count);
        }
    }

    box_mg_data_find(m->attrs, m->attr_count, data);
}

uint64_t box_mg_hash(
    uint64_t hash,
    const void *data,
    int64_t size)
{
    const uint8_t *bytes = data;
    int64_t i = 0;
    for (; i + 8 <= size; i += 8) {
        uint64_t word;
        ecs_os_memcpy(&word, bytes + i, 8);
        word *= BOX_MG_HASH_MUL;
        word ^= word >> 31;
        hash = (hash ^ word) * BOX_MG_HASH_MUL;
        hash ^= hash >> 29;
    }

    for (; i < size; i ++) {
        hash ^= bytes[i];
        hash *= BOX_MG_HASH_PRIME;
    }

    return hash;
}

/** Add attributes to a hash.
 *
 * @param hash The hash so far
 * @param attrs The attributes
 * @param count Number of attributes
 * @param elements Elements of each attribute
 * @return The hash with the attributes
 */
static uint64_t box_mg_attrs_hash(
    uint64_t hash,
    const box_mg_attr_t *attrs,
    int32_t count,
    int32_t elements)
{
    int32_t i;
    hash = box_mg_hash(hash, &count, ECS_SIZEOF(int32_t));
    for (i = 0; i < count; i ++) {
        hash = box_mg_hash(hash, attrs[i].name, BOX_MESH_ATTR_NAME);
        hash = box_mg_hash(hash, attrs[i].values, (int64_t)elements * ECS_SIZEOF(float));
    }

    return hash;
}

uint64_t box_mg_value_hash(
    uint64_t hash,
    const box_mg_value_t *value)
{
    const box_mg_mesh_t *m = &value->mesh;
    const box_mg_curves_t *c = &value->curves;
    const box_mg_points_t *p = &value->points;
    int64_t v = m->vertex_count, n = c->point_count, k = p->count;
    hash = box_mg_hash(hash, &value->type, ECS_SIZEOF(MeshValueType));
    if (value->type == MeshValueMesh) {
        hash = box_mg_hash(hash, &m->vertex_count, ECS_SIZEOF(int32_t) * 2);
        hash = box_mg_hash(hash, m->positions, v * ECS_SIZEOF(vec3));
        hash = box_mg_hash(hash, m->normals, v * ECS_SIZEOF(vec3));
        hash = box_mg_hash(hash, m->uvs, v * ECS_SIZEOF(vec2));
        hash = box_mg_hash(hash, m->indices, (int64_t)m->index_count * ECS_SIZEOF(uint32_t));
        hash = box_mg_attrs_hash(hash, m->attrs, m->attr_count, m->vertex_count);
    } else if (value->type == MeshValueCurves) {
        hash = box_mg_hash(hash, &c->curve_count, ECS_SIZEOF(int32_t) * 2);
        hash = box_mg_hash(hash, c->offsets, (c->curve_count + 1) * ECS_SIZEOF(int32_t));
        hash = box_mg_hash(hash, c->parents, c->curve_count * ECS_SIZEOF(int32_t));
        hash = box_mg_hash(hash, c->positions, n * ECS_SIZEOF(vec3));
        hash = box_mg_hash(hash, c->radii, n * ECS_SIZEOF(float));
        hash = box_mg_hash(hash, c->tangents, n * ECS_SIZEOF(vec3));
        hash = box_mg_hash(hash, c->normals, n * ECS_SIZEOF(vec3));
        hash = box_mg_attrs_hash(hash, c->attrs, c->attr_count, c->point_count);
    } else {
        hash = box_mg_hash(hash, &p->count, ECS_SIZEOF(int32_t));
        hash = box_mg_hash(hash, p->positions, k * ECS_SIZEOF(vec3));
        hash = box_mg_hash(hash, p->rotations, k * ECS_SIZEOF(versor));
        hash = box_mg_hash(hash, p->scales, k * ECS_SIZEOF(vec3));
        hash = box_mg_attrs_hash(hash, p->attrs, p->attr_count, p->count);
    }

    return hash;
}

/** Add the shares of the attribute columns of a value.
 *
 * @param attrs The attributes
 * @param count Number of attributes
 * @return The shares of their bytes
 */
static int64_t box_mg_attrs_bytes(
    const box_mg_attr_t *attrs,
    int32_t count)
{
    int64_t result = 0;
    int32_t i;
    for (i = 0; i < count; i ++) {
        result += box_mg_column_bytes(attrs[i].values);
    }

    return result;
}

int64_t box_mg_value_bytes(
    const box_mg_value_t *value)
{
    const box_mg_mesh_t *m = &value->mesh;
    const box_mg_curves_t *c = &value->curves;
    const box_mg_points_t *p = &value->points;
    int64_t result = ECS_SIZEOF(box_mg_value_t);
    if (value->type == MeshValueMesh) {
        result += box_mg_column_bytes(m->positions) + box_mg_column_bytes(m->normals) +
            box_mg_column_bytes(m->uvs) + box_mg_column_bytes(m->indices) +
            box_mg_attrs_bytes(m->attrs, m->attr_count);
    } else if (value->type == MeshValueCurves) {
        result += box_mg_column_bytes(c->offsets) + box_mg_column_bytes(c->parents) +
            box_mg_column_bytes(c->positions) + box_mg_column_bytes(c->radii) +
            box_mg_column_bytes(c->tangents) + box_mg_column_bytes(c->normals) +
            box_mg_attrs_bytes(c->attrs, c->attr_count);
    } else if (value->type == MeshValuePoints) {
        result += box_mg_column_bytes(p->positions) + box_mg_column_bytes(p->rotations) +
            box_mg_column_bytes(p->scales) + box_mg_attrs_bytes(p->attrs, p->attr_count);
    }

    return result;
}

/** Share the attribute columns of a copied value.
 *
 * @param attrs The attributes
 * @param count Number of attributes
 */
static void box_mg_attrs_share(
    box_mg_attr_t *attrs,
    int32_t count)
{
    int32_t i;
    for (i = 0; i < count; i ++) {
        box_mg_column_share(attrs[i].values);
    }
}

void box_mg_value_share(
    box_mg_value_t *dst,
    const box_mg_value_t *src)
{
    box_mg_value_clear(dst);
    dst->type = src->type;
    if (src->type == MeshValueMesh) {
        box_mg_mesh_t *m = &dst->mesh;
        *m = src->mesh;
        box_mg_column_share(m->positions);
        box_mg_column_share(m->normals);
        box_mg_column_share(m->uvs);
        box_mg_column_share(m->indices);
        box_mg_attrs_share(m->attrs, m->attr_count);
    } else if (src->type == MeshValueCurves) {
        box_mg_curves_t *c = &dst->curves;
        *c = src->curves;
        box_mg_column_share(c->offsets);
        box_mg_column_share(c->parents);
        box_mg_column_share(c->positions);
        box_mg_column_share(c->radii);
        box_mg_column_share(c->tangents);
        box_mg_column_share(c->normals);
        box_mg_attrs_share(c->attrs, c->attr_count);
    } else if (src->type == MeshValuePoints) {
        box_mg_points_t *p = &dst->points;
        *p = src->points;
        box_mg_column_share(p->positions);
        box_mg_column_share(p->rotations);
        box_mg_column_share(p->scales);
        box_mg_attrs_share(p->attrs, p->attr_count);
    }
}

/** Make the attribute columns of a value its own.
 *
 * @param attrs The attributes
 * @param count Number of attributes
 */
static void box_mg_attrs_unique(
    box_mg_attr_t *attrs,
    int32_t count)
{
    int32_t i;
    for (i = 0; i < count; i ++) {
        attrs[i].values = box_mg_column_unique(attrs[i].values);
    }
}

void box_mg_value_copy(
    box_mg_value_t *dst,
    const box_mg_value_t *src)
{
    box_mg_value_share(dst, src);
    if (dst->type == MeshValueMesh) {
        box_mg_mesh_t *m = &dst->mesh;
        m->positions = box_mg_column_unique(m->positions);
        m->normals = box_mg_column_unique(m->normals);
        m->uvs = box_mg_column_unique(m->uvs);
        m->indices = box_mg_column_unique(m->indices);
        box_mg_attrs_unique(m->attrs, m->attr_count);
    } else if (dst->type == MeshValueCurves) {
        box_mg_curves_t *c = &dst->curves;
        c->offsets = box_mg_column_unique(c->offsets);
        c->parents = box_mg_column_unique(c->parents);
        c->positions = box_mg_column_unique(c->positions);
        c->radii = box_mg_column_unique(c->radii);
        c->tangents = box_mg_column_unique(c->tangents);
        c->normals = box_mg_column_unique(c->normals);
        box_mg_attrs_unique(c->attrs, c->attr_count);
    } else if (dst->type == MeshValuePoints) {
        box_mg_points_t *p = &dst->points;
        p->positions = box_mg_column_unique(p->positions);
        p->rotations = box_mg_column_unique(p->rotations);
        p->scales = box_mg_column_unique(p->scales);
        box_mg_attrs_unique(p->attrs, p->attr_count);
    }
}

const char* box_mg_type_name(
    MeshValueType type)
{
    const char *result = "Any";
    if (type == MeshValueMesh) {
        result = "Mesh";
    } else if (type == MeshValueCurves) {
        result = "Curves";
    } else if (type == MeshValuePoints) {
        result = "Points";
    }

    return result;
}

float box_mg_lod_factor(
    float factor,
    float fallback,
    int32_t level)
{
    float f = factor > 0.0f ? glm_min(factor, 1.0f) : (factor < 0.0f ? 1.0f : fallback);
    float result = 1.0f;
    int32_t i;
    for (i = 0; i < level; i ++) {
        result *= f;
    }

    return result;
}

void box_mg_lod_rule_apply(
    const box_mesh_lod_rule_t *rule,
    void *node,
    int32_t level)
{
    float *value = ECS_OFFSET(node, rule->value);
    float rate = *(const float*)ECS_OFFSET(node, rule->rate);
    if (rule->kind == BOX_MESH_LOD_DROP) {
        float grow = rate > 0.0f ? rate : (rate < 0.0f ? 0.0f : 0.08f);
        if (grow > 0.0f) {
            *value = glm_max(*value, 0.0f) + grow * (float)level;
        }
    } else if (rule->kind == BOX_MESH_LOD_KEEP) {
        float f = box_mg_lod_factor(rate, 0.5f, level);
        if (f < 1.0f) {
            *value = (*value > 0.0f ? glm_min(*value, 1.0f) : 1.0f) * f;
        }
    }
}

/** Mix the bits of a 64 bit number, the SplitMix64 finalizer.
 *
 * @param x The number
 * @return The mixed number
 */
static uint64_t box_mg_mix(
    uint64_t x)
{
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;

    return x;
}

void box_mg_rand_seed(
    box_mg_rand_t *rand,
    int32_t seed,
    uint32_t stream)
{
    rand->state = box_mg_mix(((uint64_t)(uint32_t)seed << 32) ^ stream ^ 0x5851F42D4C957F2Dull);
}

float box_mg_rand_float(
    box_mg_rand_t *rand)
{
    rand->state += BOX_MG_HASH_MUL;

    return (float)(box_mg_mix(rand->state) >> 40) * (1.0f / 16777216.0f);
}

void box_mg_sincos(
    float angle,
    float *sine,
    float *cosine)
{
    float turn = floorf(angle * (0.5f / GLM_PIf) + 0.5f);
    float r = (angle - turn * 6.28125f) - turn * 1.9353071795864769e-3f;
    float quarter = floorf(r * (2.0f / GLM_PIf) + 0.5f);
    float y = (r - quarter * 1.5703125f) - quarter * 4.8382679489661923e-4f;
    float y2 = y * y;
    float s = y + y * y2 * (-1.0f / 6.0f + y2 * (1.0f / 120.0f + y2 * (-1.0f / 5040.0f +
        y2 * (1.0f / 362880.0f))));
    float c = 1.0f + y2 * (-0.5f + y2 * (1.0f / 24.0f + y2 * (-1.0f / 720.0f +
        y2 * (1.0f / 40320.0f))));
    int32_t q = (int32_t)quarter & 3;
    *sine = q == 0 ? s : (q == 1 ? c : (q == 2 ? -s : -c));
    *cosine = q == 0 ? c : (q == 1 ? -s : (q == 2 ? -c : s));
}

float box_mg_rand_signed(
    box_mg_rand_t *rand)
{
    return box_mg_rand_float(rand) * 2.0f - 1.0f;
}

void box_mg_euler(
    const vec3 angles,
    mat3 out)
{
    float sx, cx, sy, cy, sz, cz;
    box_mg_sincos(angles[0], &sx, &cx);
    box_mg_sincos(angles[1], &sy, &cy);
    box_mg_sincos(angles[2], &sz, &cz);
    float cycz = cy * cz, sysz = sy * sz, czsy = cz * sy, cysz = cy * sz;
    out[0][0] = cycz + sx * sysz;
    out[0][1] = cx * sz;
    out[0][2] = -czsy + cysz * sx;
    out[1][0] = -cysz + czsy * sx;
    out[1][1] = cx * cz;
    out[1][2] = cycz * sx + sysz;
    out[2][0] = cx * sy;
    out[2][1] = -sx;
    out[2][2] = cx * cy;
}

/** Gradient of a lattice point of the noise, one of the 12 edge directions of a cube.
 *
 * @param x Lattice x
 * @param y Lattice y
 * @param z Lattice z
 * @param seed Seed of the noise
 * @param d Offset of the point from the lattice point
 * @return The dot product of the gradient and the offset
 */
static float box_mg_grad(
    int32_t x,
    int32_t y,
    int32_t z,
    int32_t seed,
    const vec3 d)
{
    uint64_t h = box_mg_mix(((uint64_t)(uint32_t)x * 0x8DA6B343ull) ^
        ((uint64_t)(uint32_t)y * 0xD8163841ull << 16) ^
        ((uint64_t)(uint32_t)z * 0xCB1AB31Full << 32) ^ (uint64_t)(uint32_t)seed);
    int32_t g = (int32_t)(h % 12);
    float u = g < 8 ? d[0] : d[1];
    float v = g < 4 ? d[1] : d[2];

    return ((g & 1) ? -u : u) + ((g & 2) ? -v : v);
}

/** Quintic fade of the noise.
 *
 * @param t Fraction in the cell
 * @return The weight
 */
static float box_mg_fade(
    float t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

/** Gradient noise of a point, about -1..1.
 *
 * @param p The point
 * @param seed Seed of the noise
 * @return The noise
 */
static float box_mg_noise1(
    const vec3 p,
    int32_t seed)
{
    float fx = floorf(p[0]), fy = floorf(p[1]), fz = floorf(p[2]);
    int32_t x = (int32_t)fx, y = (int32_t)fy, z = (int32_t)fz, i;
    vec3 f = { p[0] - fx, p[1] - fy, p[2] - fz };
    float c[8];
    for (i = 0; i < 8; i ++) {
        int32_t ox = i & 1, oy = (i >> 1) & 1, oz = (i >> 2) & 1;
        vec3 d = { f[0] - (float)ox, f[1] - (float)oy, f[2] - (float)oz };
        c[i] = box_mg_grad(x + ox, y + oy, z + oz, seed, d);
    }

    float u = box_mg_fade(f[0]), v = box_mg_fade(f[1]), w = box_mg_fade(f[2]);
    float x00 = c[0] + (c[1] - c[0]) * u, x10 = c[2] + (c[3] - c[2]) * u;
    float x01 = c[4] + (c[5] - c[4]) * u, x11 = c[6] + (c[7] - c[6]) * u;
    float y0 = x00 + (x10 - x00) * v, y1 = x01 + (x11 - x01) * v;

    return y0 + (y1 - y0) * w;
}

float box_mg_noise(
    const vec3 p,
    int32_t octaves,
    int32_t seed)
{
    float sum = 0.0f, amplitude = 1.0f, total = 0.0f, frequency = 1.0f;
    int32_t i;
    for (i = 0; i < octaves; i ++) {
        vec3 q = { p[0] * frequency, p[1] * frequency, p[2] * frequency };
        sum += amplitude * box_mg_noise1(q, seed + i * 1013);
        total += amplitude;
        amplitude *= 0.5f;
        frequency *= 2.0f;
    }

    return total > 0.0f ? sum / total : 0.0f;
}

/** Pick a unit vector perpendicular to a unit tangent, toward +Y unless the tangent is
 * nearly vertical, then toward +Z.
 *
 * @param tangent The tangent
 * @param out Receives the normal
 */
static void box_mg_pick_normal(
    const vec3 tangent,
    vec3 out)
{
    vec3 up = { 0.0f, 1.0f, 0.0f };
    if (fabsf(tangent[1]) > 0.99f) {
        glm_vec3_copy((vec3){ 0.0f, 0.0f, 1.0f }, up);
    }

    glm_vec3_scale((float*)tangent, glm_vec3_dot(up, (float*)tangent), out);
    glm_vec3_sub(up, out, out);
    glm_vec3_normalize(out);
}

/** Compute the tangents of a curve by the directions to its neighbors.
 *
 * @param curves The curves
 * @param first First point of the curve
 * @param count Points of the curve
 */
static void box_mg_curve_tangents(
    box_mg_curves_t *curves,
    int32_t first,
    int32_t count)
{
    int32_t i;
    for (i = 0; i < count; i ++) {
        int32_t a = first + (i > 0 ? i - 1 : 0), b = first + (i < count - 1 ? i + 1 : i);
        vec3 t;
        glm_vec3_sub(curves->positions[b], curves->positions[a], t);
        if (glm_vec3_norm2(t) < 1e-20f) {
            glm_vec3_copy(i > 0 ? curves->tangents[first + i - 1] : (vec3){ 0, 1, 0 }, t);
        }

        glm_vec3_normalize_to(t, curves->tangents[first + i]);
    }
}

void box_mg_curves_frames(
    box_mg_curves_t *curves)
{
    box_mg_curves_frames_range(curves, 0, curves->curve_count);
}

void box_mg_curves_frames_range(
    box_mg_curves_t *curves,
    int32_t from,
    int32_t to)
{
    int32_t c, i;
    curves->tangents = box_mg_column_unique(curves->tangents);
    curves->normals = box_mg_column_unique(curves->normals);
    for (c = from; c < to; c ++) {
        int32_t first = curves->offsets[c], count = curves->offsets[c + 1] - first;
        if (count <= 0) {
            continue;
        }

        box_mg_curve_tangents(curves, first, count);
        box_mg_pick_normal(curves->tangents[first], curves->normals[first]);
        for (i = 1; i < count; i ++) {
            float *x0 = curves->positions[first + i - 1], *x1 = curves->positions[first + i];
            float *t0 = curves->tangents[first + i - 1], *t1 = curves->tangents[first + i];
            float *r0 = curves->normals[first + i - 1], *r1 = curves->normals[first + i];
            vec3 v1, rl, tl, v2;
            glm_vec3_sub(x1, x0, v1);
            float c1 = glm_vec3_dot(v1, v1);
            if (c1 < 1e-20f) {
                glm_vec3_copy(r0, r1);
                continue;
            }

            glm_vec3_scale(v1, 2.0f * glm_vec3_dot(v1, r0) / c1, rl);
            glm_vec3_sub(r0, rl, rl);
            glm_vec3_scale(v1, 2.0f * glm_vec3_dot(v1, t0) / c1, tl);
            glm_vec3_sub(t0, tl, tl);
            glm_vec3_sub(t1, tl, v2);
            float c2 = glm_vec3_dot(v2, v2);
            if (c2 > 1e-20f) {
                glm_vec3_scale(v2, 2.0f * glm_vec3_dot(v2, rl) / c2, v2);
                glm_vec3_sub(rl, v2, rl);
            }

            glm_vec3_scale(t1, glm_vec3_dot(rl, t1), v2);
            glm_vec3_sub(rl, v2, rl);
            if (glm_vec3_norm2(rl) < 1e-12f) {
                box_mg_pick_normal(t1, r1);
            } else {
                glm_vec3_normalize_to(rl, r1);
            }
        }
    }
}

float box_mg_curve_lengths(
    const box_mg_curves_t *curves,
    int32_t curve,
    float *lengths)
{
    int32_t first = curves->offsets[curve], count = curves->offsets[curve + 1] - first, i;
    float length = 0.0f;
    for (i = 0; i < count; i ++) {
        if (i) {
            length += glm_vec3_distance(curves->positions[first + i - 1],
                curves->positions[first + i]);
        }

        lengths[i] = length;
    }

    return length;
}

void box_mg_curves_tips(
    box_mg_curves_t *curves)
{
    float *tip = box_mg_attr_add(curves->attrs, &curves->attr_count, "tip", curves->point_count);
    int32_t c;
    bool *parent = ecs_os_calloc_n(bool, curves->curve_count + 1);
    for (c = 0; c < curves->curve_count; c ++) {
        int32_t p = curves->parents[c];
        if (p >= 0 && p < curves->curve_count) {
            parent[p] = true;
        }
    }

    for (c = 0; tip && c < curves->curve_count; c ++) {
        int32_t first = curves->offsets[c], last = curves->offsets[c + 1] - 1, i;
        for (i = first; i <= last; i ++) {
            tip[i] = i == last && !parent[c] ? 1.0f : 0.0f;
        }
    }

    ecs_os_free(parent);
}

void box_mg_scale(
    const vec3 in,
    vec3 out)
{
    int32_t i;
    for (i = 0; i < 3; i ++) {
        out[i] = in[i] != 0.0f ? in[i] : 1.0f;
    }
}

void box_mg_turn(
    vec3 v,
    const vec3 axis,
    float angle)
{
    float s = 0.0f, c = 1.0f, d = glm_vec3_dot((float*)axis, v);
    vec3 cross, out;
    if (angle != 0.0f) {
        box_mg_sincos(angle, &s, &c);
        glm_vec3_cross((float*)axis, v, cross);
        glm_vec3_scale(v, c, out);
        glm_vec3_muladds(cross, s, out);
        glm_vec3_muladds((float*)axis, d * (1.0f - c), out);
        glm_vec3_copy(out, v);
    }
}
