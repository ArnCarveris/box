/**
 * @file portal/shading.c
 * @brief Packs the shading block of a view: the boxes of the sectors, a record per sector, the
 * entries the sectors are seen through with their fog chains, and the lights through portals.
 *
 * Header: boxes, records, offset of the records, 1 + sector of the eye. Box: min, sector, max,
 * mover slot + 1, at rest; the 3 world to rest rows of the movers follow. Record: sky (below 0 the
 * scene's) and sun (below 0 shadowed), fog, entries and lights, ground.
 *
 * Entry: planes and links, the planes, then plane and fog of each link, nearest first. Light: index
 * (-1 the sun), openings and size; pass; the openings. After the records: the open portals of the
 * outdoors into sectors (box_portal_shade_facings).
 */

#include "shading.h"

/** Ambient of a record that keeps the ambient of the scene: the outdoors */
#define BOX_PORTAL_SHADE_SCENE_AMBIENT (-1.0f)

/** Whether a portal of the index is an open opening between the outdoors and a sector of the
 * scene of a view, which outdoor surfaces facing it take the sector of (box_portal_shade_facings).
 *
 * @param desc What the view sees
 * @param i Index of the portal
 * @return Whether it is one
 */
static bool box_portal_shade_facing(
    const box_portal_shade_desc_t *desc,
    int32_t i)
{
    const box_portal_portal_t *p = ecs_vec_get_t(&desc->index->portals, box_portal_portal_t, i);
    const box_portal_aperture_t *a = ecs_vec_get_t(desc->apertures, box_portal_aperture_t, i);

    return p->scene == desc->scene && (p->front == 0) != (p->back == 0) && a->open;
}

/** Get how many vec4 the openings between the outdoors and the sectors take.
 *
 * @param count The openings
 * @return The vec4 of their count, of each and of each group
 */
static int32_t box_portal_shade_facings_size(
    int32_t count)
{
    return 1 + 3 * count +
        (count + BOX_PORTAL_SHADE_FACING_GROUP - 1) / BOX_PORTAL_SHADE_FACING_GROUP;
}

/** Write the sphere round what faces each group of openings.
 *
 * @param out The vec4 of the count, followed by the openings and room for the spheres
 */
static void box_portal_shade_facing_groups(
    vec4 *out)
{
    int32_t i, k, count = (int32_t)out[0][0];
    vec4 *sphere = &out[1 + 3 * count];
    for (i = 0; i < count; i += BOX_PORTAL_SHADE_FACING_GROUP, sphere ++) {
        int32_t end = glm_min(i + BOX_PORTAL_SHADE_FACING_GROUP, count);
        vec3 min, max;
        float radius = 0;
        glm_vec3_copy(out[1 + 3 * i], min);
        glm_vec3_copy(out[1 + 3 * i], max);
        for (k = i + 1; k < end; k ++) {
            glm_vec3_minv(min, out[1 + 3 * k], min);
            glm_vec3_maxv(max, out[1 + 3 * k], max);
        }

        glm_vec3_center(min, max, *sphere);
        for (k = i; k < end; k ++) {
            radius = glm_max(radius, glm_vec3_distance(*sphere, out[1 + 3 * k]) +
                sqrtf(out[3 + 3 * k][3]));
        }

        (*sphere)[3] = radius * radius;
    }
}

/** Write the openings between the outdoors and the sectors: a count, then per opening its center
 * and sector, half its width and the side of its sector (1 along the cross of width and height,
 * -1 against it), half its height and its reach squared, how far what faces it lies at most.
 *
 * Then the sphere of each BOX_PORTAL_SHADE_FACING_GROUP of them, its center and radius squared.
 *
 * @param desc What the view sees
 * @param out The vec4 of the count, followed by room for the openings
 */
static void box_portal_shade_facings(
    const box_portal_shade_desc_t *desc,
    vec4 *out)
{
    int32_t i, count = 0, portals = ecs_vec_count(&desc->index->portals);

    for (i = 0; i < portals; i ++) {
        if (box_portal_shade_facing(desc, i)) {
            const box_portal_portal_t *p = ecs_vec_get_t(
                &desc->index->portals, box_portal_portal_t, i);
            const box_portal_aperture_t *a = ecs_vec_get_t(
                desc->apertures, box_portal_aperture_t, i);
            float *o = out[1 + 3 * count];
            vec3 cross;
            glm_vec3_cross(ECS_CONST_CAST(float*, a->right), ECS_CONST_CAST(float*, a->up), cross);
            float toward = glm_vec3_dot(cross, ECS_CONST_CAST(float*, a->normal)) *
                (p->back ? 1.0f : -1.0f);

            glm_vec3_copy(ECS_CONST_CAST(float*, a->center), o);
            o[3] = (float)(p->back ? p->back : p->front);
            glm_vec3_copy(ECS_CONST_CAST(float*, a->right), out[2 + 3 * count]);
            out[2 + 3 * count][3] = toward >= 0 ? 1.0f : -1.0f;
            glm_vec3_copy(ECS_CONST_CAST(float*, a->up), out[3 + 3 * count]);
            float reach = BOX_PORTAL_SHADE_FACING +
                sqrtf(glm_vec3_norm2(out[2 + 3 * count]) + glm_vec3_norm2(out[3 + 3 * count]));
            out[3 + 3 * count][3] = reach * reach;
            count ++;
        }
    }

    out[0][0] = (float)count;
    box_portal_shade_facing_groups(out);
}

/** Get the fog of a sector.
 *
 * @param world The world
 * @param index The index
 * @param sector Index of the sector
 * @param out Receives the fog color and density, zero for the outdoors
 */
static void box_portal_shade_fog(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    int32_t sector,
    float *out)
{
    const box_sector_t *a = ecs_vec_get_t(&index->sector->sectors, box_sector_t, sector);
    const SectorFog *fog = a->entity && ecs_is_alive(world, a->entity)
        ? ecs_get(world, a->entity, SectorFog)
        : NULL;

    glm_vec4_zero(out);
    if (fog) {
        glm_vec4(ECS_CONST_CAST(float*, fog->color), fog->density, out);
    }
}

void box_portal_shade_ambient(
    const ecs_world_t *world,
    ecs_entity_t sector,
    vec3 sky,
    vec3 ground)
{
    const AmbientLight *a = ecs_get(world, sector, AmbientLight);

    glm_vec3_zero(sky);
    glm_vec3_zero(ground);

    if (a) {
        const uint8_t above[3] = { a->sky.r, a->sky.g, a->sky.b };
        const uint8_t below[3] = { a->ground.r, a->ground.g, a->ground.b };
        float intensity = glm_max(a->intensity, 0.0f);
        int32_t c;

        for (c = 0; c < 3; c ++) {
            sky[c] = box_srgb_to_linear((float)above[c] / 255.0f) * intensity;
            ground[c] = box_srgb_to_linear((float)below[c] / 255.0f) * intensity;
        }
    }
}

/** Write the header, the boxes of the sectors, their records and the openings between the
 * outdoors and the sectors.
 *
 * @param world The world
 * @param desc What the view sees
 * @param boxed Per sector, whether its boxes go into the block
 * @param out The block, its header at first
 * @param first Index of the first vec4 of the block in out
 * @param max vec4 the block may take at most
 * @return Whether they fit
 */
static bool box_portal_shade_sectors(
    const ecs_world_t *world,
    const box_portal_shade_desc_t *desc,
    const bool *boxed,
    ecs_vec_t *out,
    int32_t first,
    int32_t max)
{
    const box_portal_index_t *index = desc->index;
    int32_t sector_count = ecs_vec_count(&index->sector->sectors);
    int32_t box_count = ecs_vec_count(&index->sector->boxes);
    int32_t movers = ecs_vec_count(&index->sector->movers);
    int32_t portals = ecs_vec_count(&index->portals);
    int32_t i, boxes = 0, facings = 0, at, size, records;
    bool result;

    for (i = 0; i < box_count; i ++) {
        boxes += boxed[ecs_vec_get_t(&index->sector->boxes, box_sector_box_t, i)->sector] ? 1 : 0;
    }

    for (i = 0; i < portals; i ++) {
        facings += box_portal_shade_facing(desc, i) ? 1 : 0;
    }

    records = 1 + 2 * boxes + 3 * movers;
    size = records + BOX_PORTAL_SHADE_RECORD * sector_count +
        box_portal_shade_facings_size(facings);
    result = size <= max;
    if (result) {
        ecs_vec_grow_t(NULL, out, vec4, size);
        ecs_os_memset(ecs_vec_get_t(out, vec4, first), 0, size * ECS_SIZEOF(vec4));
        glm_vec4_copy((vec4){ (float)boxes, (float)sector_count, (float)records, 1.0f },
            *ecs_vec_get_t(out, vec4, first));
        at = first + 1;

        for (i = 0; i < box_count; i ++) {
            const box_sector_box_t *b = ecs_vec_get_t(&index->sector->boxes, box_sector_box_t, i);
            int32_t mover = ecs_vec_get_t(&index->sector->sectors, box_sector_t, b->sector)->mover;
            float *lo, *hi;

            if (!boxed[b->sector]) {
                continue;
            }

            if (mover >= 0) {
                b = ecs_vec_get_t(&index->sector->rest_boxes, box_sector_box_t, i);
            }

            lo = *ecs_vec_get_t(out, vec4, at ++);
            hi = *ecs_vec_get_t(out, vec4, at ++);
            glm_vec3_copy(ECS_CONST_CAST(float*, b->min), lo);
            glm_vec3_copy(ECS_CONST_CAST(float*, b->max), hi);
            lo[3] = (float)b->sector;
            hi[3] = (float)(mover + 1);
        }

        for (i = 0; i < movers; i ++) {
            box_sector_mover_rows(index->sector, i, ecs_vec_get_t(out, vec4, at));
            at += 3;
        }

        for (i = 0; i < sector_count; i ++) {
            const box_sector_t *a = ecs_vec_get_t(&index->sector->sectors, box_sector_t, i);
            bool sector = a->entity && ecs_is_alive(world, a->entity);
            const SectorLight *light = sector ? ecs_get(world, a->entity, SectorLight) : NULL;
            float sun = light ? glm_max(light->sun, 0) : 0;
            float *ambient = *ecs_vec_get_t(out, vec4, at + i * BOX_PORTAL_SHADE_RECORD);
            float *fog = *ecs_vec_get_t(out, vec4, at + i * BOX_PORTAL_SHADE_RECORD + 1);

            glm_vec4_copy((vec4){ BOX_PORTAL_SHADE_SCENE_AMBIENT, 0, 0, 0 }, ambient);
            if (sector) {
                box_portal_shade_ambient(world, a->entity, ambient,
                    *ecs_vec_get_t(out, vec4, at + i * BOX_PORTAL_SHADE_RECORD + 3));
                if (a->apart) {
                    ambient[0] = BOX_PORTAL_SHADE_SCENE_AMBIENT;
                }

                ambient[3] = sun * (desc->own == i ? -1.0f : 1.0f);
                (*ecs_vec_get_t(out, vec4, at + i * BOX_PORTAL_SHADE_RECORD + 3))[3] =
                    *ecs_vec_get_t(&index->placed, bool, i) ? 0.0f : 1.0f;
                box_portal_shade_fog(world, index, i, fog);
                if (desc->sunlit && sun > 0) {
                    desc->sunlit[i] = true;
                }
            }
        }

        box_portal_shade_facings(desc,
            ecs_vec_get_t(out, vec4, at + BOX_PORTAL_SHADE_RECORD * sector_count));
    }

    return result;
}

/** Append an entry: its planes and the chain of portals it is seen through, nearest first,
 * each with the fog of the sector in front of it.
 *
 * @param world The world
 * @param desc What the view sees
 * @param entry Index of the entry
 * @param out The block, appended to
 * @param end Index in out the block may not reach
 * @return Whether it fit
 */
static bool box_portal_shade_entry(
    const ecs_world_t *world,
    const box_portal_shade_desc_t *desc,
    int32_t entry,
    ecs_vec_t *out,
    int32_t end)
{
    const box_portal_entry_t *entries = ecs_vec_first_t(&desc->vis->entries, box_portal_entry_t);
    const box_portal_entry_t *e = &entries[entry];
    int32_t chain[BOX_PORTAL_DEPTH_MAX + 1], depth = 0, links, planes, i, at, k;
    bool result;

    for (i = entry; entries[i].parent >= 0 && depth <= BOX_PORTAL_DEPTH_MAX;
        i = entries[i].parent)
    {
        chain[depth ++] = i;
    }

    planes = e->whole ? 0 : glm_min(e->hull_count + 1, e->plane_count);
    links = glm_min(depth, BOX_PORTAL_SHADE_LINKS);
    result = ecs_vec_count(out) + 1 + planes + 2 * links <= end;

    if (result) {
        at = ecs_vec_count(out);
        ecs_vec_grow_t(NULL, out, vec4, 1 + planes + 2 * links);
        glm_vec4_copy((vec4){ (float)planes, (float)links, 0, 0 },
            *ecs_vec_get_t(out, vec4, at ++));

        for (k = 0; k < planes; k ++) {
            glm_vec4_copy(ECS_CONST_CAST(float*, e->planes[k]), *ecs_vec_get_t(out, vec4, at ++));
        }

        for (k = 0; k < links; k ++) {
            const box_portal_entry_t *link = &entries[chain[depth - 1 - k]];
            const box_portal_portal_t *p = ecs_vec_get_t(
                &desc->index->portals, box_portal_portal_t, link->via);
            float *plane = *ecs_vec_get_t(out, vec4, at ++);

            glm_vec3_copy(ECS_CONST_CAST(float*, p->normal), plane);
            plane[3] = p->d;
            box_portal_shade_fog(world, desc->index, entries[link->parent].sector,
                *ecs_vec_get_t(out, vec4, at ++));
        }
    }

    return result;
}

/** Append the entries of a sector and write where they are into its record, those that show only
 * the sky last, as a point in none takes the first. A sector the traversal does not see fogs
 * nothing: its fog is cleared.
 *
 * @param world The world
 * @param desc What the view sees
 * @param sector Index of the sector
 * @param record The third vec4 of its record
 * @param out The block, appended to
 * @param first Index of the first vec4 of the block in out
 * @param end Index in out the block may not reach
 */
static void box_portal_shade_entries(
    const ecs_world_t *world,
    const box_portal_shade_desc_t *desc,
    int32_t sector,
    int32_t record,
    ecs_vec_t *out,
    int32_t first,
    int32_t end)
{
    const box_portal_entry_t *entries = ecs_vec_first_t(&desc->vis->entries, box_portal_entry_t);
    int32_t i, k, count = ecs_vec_count(&desc->vis->entries), kept = 0, start = ecs_vec_count(out);
    int32_t max = sector ? BOX_PORTAL_SHADE_SECTOR_ENTRIES : BOX_PORTAL_SHADE_OUTDOOR_ENTRIES;
    bool fits = true, seen = false;

    for (k = 0; k < 2 * count; k ++) {
        i = k % count;
        if (entries[i].sector == sector && entries[i].sky_only == (k >= count)) {
            seen = true;

            if (kept < max && fits) {
                fits = box_portal_shade_entry(world, desc, i, out, end);
                kept += fits ? 1 : 0;
            }
        }
    }

    float *slot = *ecs_vec_get_t(out, vec4, record);
    slot[0] = (float)(start - first);
    slot[1] = (float)kept;

    if (!seen) {
        glm_vec4_zero(*ecs_vec_get_t(out, vec4, record - 1));
    }
}

/** Mark the sectors the sun lights through the portals of a sector: the sector and those its light
 * crosses on the way from the outdoors, whose casters shadow it.
 *
 * @param desc What the view sees, whose sunlit receives the marks
 * @param sector Index of the sector
 * @param through The lights through its portals
 * @param count Lights through its portals
 */
static void box_portal_shade_sunlit(
    const box_portal_shade_desc_t *desc,
    int32_t sector,
    const box_portal_through_t *through,
    int32_t count)
{
    int32_t i, k;
    for (i = 0; desc->sunlit && i < count; i ++) {
        const box_portal_through_t *t = &through[i];
        if (t->light >= 0) {
            continue;
        }

        desc->sunlit[sector] = true;
        for (k = 0; k < t->count; k ++) {
            const box_portal_portal_t *p = ecs_vec_get_t(&desc->index->portals,
                box_portal_portal_t, t->portals[k]);
            desc->sunlit[p->front] = true;
            desc->sunlit[p->back] = true;
        }
    }
}

/** Append the lights that shine into a sector through its portals and write where they are
 * into its record.
 *
 * @param desc What the view sees
 * @param sector Index of the sector
 * @param record The third vec4 of its record
 * @param out The block, appended to
 * @param first Index of the first vec4 of the block in out
 * @param end Index in out the block may not reach
 */
static void box_portal_shade_throughs(
    const box_portal_shade_desc_t *desc,
    int32_t sector,
    int32_t record,
    ecs_vec_t *out,
    int32_t first,
    int32_t end)
{
    box_portal_through_t through[BOX_PORTAL_THROUGH_MAX];
    int32_t count = box_portal_through(desc->index, desc->apertures, sector, desc->lights,
        desc->light_count, desc->sun, desc->eye, through, BOX_PORTAL_THROUGH_MAX);
    int32_t start = ecs_vec_count(out), room = (end - start) / BOX_PORTAL_SHADE_THROUGH;
    int32_t i, k;

    count = glm_max(glm_min(count, room), 0);
    if (count) {
        ecs_vec_grow_t(NULL, out, vec4, count * BOX_PORTAL_SHADE_THROUGH);
        ecs_os_memset(ecs_vec_get_t(out, vec4, start), 0,
            count * BOX_PORTAL_SHADE_THROUGH * ECS_SIZEOF(vec4));
    }

    for (i = 0; i < count; i ++) {
        const box_portal_through_t *t = &through[i];
        vec4 *rec = ecs_vec_get_t(out, vec4, start + i * BOX_PORTAL_SHADE_THROUGH);
        float size = t->light < 0 || desc->lights[t->light].sun
            ? BOX_PORTAL_SUN_SOFT * BOX_PORTAL_SUN_FAR
            : BOX_PORTAL_LIGHT_SIZE;

        glm_vec4_copy((vec4){ (float)t->light, (float)t->count, size, 0 }, rec[0]);
        glm_vec3_copy(ECS_CONST_CAST(float*, t->pass), rec[1]);

        for (k = 0; k < t->count; k ++) {
            const box_portal_aperture_t *a = &t->apertures[k];
            glm_vec3_copy(ECS_CONST_CAST(float*, a->center), rec[2 + 3 * k]);
            glm_vec3_copy(ECS_CONST_CAST(float*, a->right), rec[3 + 3 * k]);
            glm_vec3_copy(ECS_CONST_CAST(float*, a->up), rec[4 + 3 * k]);
        }
    }

    box_portal_shade_sunlit(desc, sector, through, count);

    float *slot = *ecs_vec_get_t(out, vec4, record);
    slot[2] = (float)(start - first);
    slot[3] = (float)count;
}

/** Mark the sectors whose boxes go into the block and those that get lights through portals:
 * with a traversal the seen sectors and, for the boxes, their neighbours; without one every sector
 * of the scene, and the nearest of them for the lights.
 *
 * @param desc What the view sees
 * @param seen Whether the traversal can be used
 * @param boxed Receives per sector whether its boxes go into the block
 * @param lit Receives per sector whether it gets lights through portals
 */
static void box_portal_shade_mark(
    const box_portal_shade_desc_t *desc,
    bool seen,
    bool *boxed,
    bool *lit)
{
    const box_portal_index_t *index = desc->index;
    int32_t i, k, count = ecs_vec_count(&index->sector->sectors);
    float *distance = ecs_os_calloc_n(float, count);

    for (i = 1; i < count; i ++) {
        const box_sector_t *a = ecs_vec_get_t(&index->sector->sectors, box_sector_t, i);
        vec3 center = { (a->min[0] + a->max[0]) * 0.5f, (a->y + a->top) * 0.5f,
            (a->min[1] + a->max[1]) * 0.5f };

        boxed[i] = !seen && a->scene == desc->scene;
        distance[i] = glm_vec3_distance(center, ECS_CONST_CAST(float*, desc->eye));
    }

    lit[0] = true;
    if (seen) {
        const box_portal_entry_t *entries = ecs_vec_first_t(&desc->vis->entries,
            box_portal_entry_t);

        for (i = 0; i < ecs_vec_count(&desc->vis->entries); i ++) {
            box_portal_links_t a = box_portal_sector_links(index, entries[i].sector);
            const int32_t *links = ecs_vec_first_t(&index->links, int32_t);

            lit[entries[i].sector] = true;
            boxed[entries[i].sector] = entries[i].sector != 0;

            for (k = 0; k < a.count; k ++) {
                const box_portal_portal_t *p = ecs_vec_get_t(&index->portals,
                    box_portal_portal_t, links[a.first + k]);
                boxed[p->front] = p->front != 0;
                boxed[p->back] = p->back != 0;
            }
        }
    } else {
        for (k = 0; k < BOX_PORTAL_SHADE_NEAR_SECTORS; k ++) {
            int32_t best = -1;

            for (i = 1; i < count; i ++) {
                bool candidate = boxed[i] && !lit[i];
                if (candidate && (best < 0 || distance[i] < distance[best])) {
                    best = i;
                }
            }

            if (best >= 0) {
                lit[best] = true;
            }
        }
    }

    ecs_os_free(distance);
}

bool box_portal_shade_pack(
    const ecs_world_t *world,
    const box_portal_shade_desc_t *desc,
    ecs_vec_t *out,
    int32_t max)
{
    const box_portal_index_t *index = desc->index;
    int32_t count = index ? ecs_vec_count(&index->sector->sectors) : 0;
    int32_t first = ecs_vec_count(out), i;
    bool *boxed = ecs_os_calloc_n(bool, count);
    bool *lit = ecs_os_calloc_n(bool, count);
    bool seen = desc->vis && !desc->vis->truncated && desc->vis->scene == desc->scene &&
        ecs_vec_count(&desc->vis->entries) > 0;
    bool result = count > 1 && box_sector_index_has(index->sector, desc->scene);

    ecs_assert(!result || ecs_vec_count(desc->apertures) == ecs_vec_count(&index->portals),
        ECS_INVALID_PARAMETER, "the apertures are not those of the index");

    if (result) {
        box_portal_shade_mark(desc, seen, boxed, lit);
        result = box_portal_shade_sectors(world, desc, boxed, out, first, max);
    }

    for (i = 0; i < count && result; i ++) {
        const box_sector_t *a = ecs_vec_get_t(&index->sector->sectors, box_sector_t, i);
        int32_t record = first + (int32_t)(*ecs_vec_get_t(out, vec4, first))[2] +
            i * BOX_PORTAL_SHADE_RECORD + 2;

        if (i && a->scene != desc->scene) {
            continue;
        }

        if (seen) {
            box_portal_shade_entries(world, desc, i, record, out, first, first + max);
        }

        if (lit[i]) {
            box_portal_shade_throughs(desc, i, record, out, first, first + max);
        }
    }

    if (result && desc->eye) {
        vec4 *header = ecs_vec_get_t(out, vec4, first);
        (*header)[3] = 1.0f + (float)box_portal_shade_sector(header, desc->eye, NULL);
    }

    ecs_os_free(boxed);
    ecs_os_free(lit);

    return result;
}

/** Find the sector an outdoor point faces into through an opening of the outdoors (after the
 * records of a shading block) within BOX_PORTAL_SHADE_FACING along a normal.
 *
 * @param block The block
 * @param p The point, in world space
 * @param normal Unit direction the point faces
 * @return Index of the sector, 0 for none
 */
static int32_t box_portal_shade_facing_sector(
    const vec4 *block,
    const float *p,
    const float *normal)
{
    int32_t at = (int32_t)block[0][2] + BOX_PORTAL_SHADE_RECORD * (int32_t)block[0][1];
    int32_t i, count = (int32_t)block[at][0], result = 0;

    for (i = 0; i < count && !result; i ++) {
        const float *group = block[at + 1 + 3 * count + i / BOX_PORTAL_SHADE_FACING_GROUP];
        if (!(i % BOX_PORTAL_SHADE_FACING_GROUP) &&
            glm_vec3_distance2(ECS_CONST_CAST(float*, group), ECS_CONST_CAST(float*, p)) >
                group[3])
        {
            i += BOX_PORTAL_SHADE_FACING_GROUP - 1;
            continue;
        }

        const float *c = block[at + 1 + 3 * i];
        const float *r = block[at + 2 + 3 * i];
        const float *u = block[at + 3 + 3 * i];
        vec3 toward, to_center, hit;
        if (glm_vec3_distance2(ECS_CONST_CAST(float*, c), ECS_CONST_CAST(float*, p)) > u[3]) {
            continue;
        }

        glm_vec3_cross(ECS_CONST_CAST(float*, r), ECS_CONST_CAST(float*, u), toward);
        glm_vec3_normalize(toward);
        glm_vec3_scale(toward, r[3], toward);
        float d = glm_vec3_dot(ECS_CONST_CAST(float*, normal), toward);
        glm_vec3_sub(ECS_CONST_CAST(float*, c), ECS_CONST_CAST(float*, p), to_center);
        float t = d > BOX_PORTAL_SHADE_FACING_COS ? glm_vec3_dot(to_center, toward) / d : -1.0f;

        if (t > 0 && t < BOX_PORTAL_SHADE_FACING) {
            glm_vec3_scale(ECS_CONST_CAST(float*, normal), t, hit);
            glm_vec3_sub(hit, to_center, hit);
            if (fabsf(glm_vec3_dot(hit, ECS_CONST_CAST(float*, r))) <=
                    glm_vec3_dot(ECS_CONST_CAST(float*, r), ECS_CONST_CAST(float*, r)) &&
                fabsf(glm_vec3_dot(hit, ECS_CONST_CAST(float*, u))) <=
                    glm_vec3_dot(ECS_CONST_CAST(float*, u), ECS_CONST_CAST(float*, u)))
            {
                result = (int32_t)c[3];
            }
        }
    }

    return result;
}

int32_t box_portal_shade_sector(
    const vec4 *block,
    const float *p,
    const float *normal)
{
    int32_t i, k, boxes = (int32_t)block[0][0], result = 0;
    bool found = false;

    for (i = 0; i < boxes && !found; i ++) {
        const float *lo = block[1 + 2 * i];
        const float *hi = block[2 + 2 * i];
        int32_t mover = (int32_t)hi[3];
        vec3 at, point = {0, 0, 0}, spread;

        glm_vec3_copy(ECS_CONST_CAST(float*, p), at);
        if (mover > 0) {
            box_sector_rows_box(&block[1 + 2 * boxes + 3 * (mover - 1)], p, point, at, spread);
        }

        found = true;
        for (k = 0; k < 3; k ++) {
            found = found && at[k] >= lo[k] && at[k] <= hi[k];
        }

        result = found ? (int32_t)lo[3] : 0;
    }

    if (!found && normal) {
        result = box_portal_shade_facing_sector(block, p, normal);
    }

    return result;
}
