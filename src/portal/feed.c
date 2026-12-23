/**
 * @file portal/feed.c
 * @brief The feed of each end of a warp: a screen on the portal that shows, with MappingScreen,
 * what a camera sees from where the warp takes the camera of the window view
 * (box_portal_warp_point and box_portal_warp_vector), in the sector the warp leads to.
 */

#include "portal.h"
#include <stdlib.h>

ECS_TAG_DECLARE(PortalFeedEye);
ECS_COMPONENT_DECLARE(PortalFeedClip);

/** Distance a screen stands behind its opening while the eye is that near it, in near distances
 * of the window camera, so an eye about to cross does not clip the screen away and see what stands
 * behind it */
#define BOX_PORTAL_FEED_BEHIND (2.0f)

bool box_portal_warp_direct(void)
{
    static int32_t direct = -1;

    if (direct < 0) {
        direct = getenv("BOX_WARP_DIRECT") != NULL;
    }

    return direct == 1;
}

/** The entities of the feed of a warp end */
typedef struct box_portal_feed_t {
    ecs_entity_t surface;   /**< Surface that renders the feed into the texture (warp_feed) */
    ecs_entity_t texture;   /**< Texture entity the screen samples */
    ecs_entity_t camera;    /**< Camera of the feed */
    ecs_entity_t screen;    /**< Quad on the portal that shows the feed (warp_screen) */
} box_portal_feed_t;

/** What the feeds follow this frame: the camera of the window view and its aspect */
typedef struct box_portal_viewer_t {
    const View *view;           /**< The window view */
    WorldTransform transform;   /**< World transform of its camera */
    Camera camera;              /**< Its camera */
    float height;               /**< Height of its surface in points */
    float aspect;               /**< Width over height of what it shows */
} box_portal_viewer_t;

/** Find the camera of the window view and the size it renders at.
 *
 * @param world The world
 * @param out Receives the viewer
 * @return Whether there is a perspective window view with a camera and a size
 */
static bool box_portal_feed_viewer(
    ecs_world_t *world,
    box_portal_viewer_t *out)
{
    ecs_entity_t view = box_portal_window_view(world);
    const WorldTransform *transform = NULL;
    const Camera *camera = NULL;
    float width = 0, height = 0;
    bool result = false;

    out->view = view ? ecs_get(world, view, View) : NULL;
    transform = out->view
        ? box_transform_world(world, out->view->camera, &out->transform)
        : NULL;
    camera = transform ? ecs_get(world, out->view->camera, Camera) : NULL;

    if (camera && !camera->ortho && box_surface_view_size(world, NULL, view, &width, &height) &&
        width > 0 && height > 0)
    {
        out->transform = *transform;
        out->camera = *camera;
        out->height = height;
        out->aspect = camera->aspect_ratio > 0 ? camera->aspect_ratio : width / height;
        result = true;
    }

    return result;
}

/** Get a child by name, created when it does not exist.
 *
 * @param world The world
 * @param parent The parent
 * @param name Name of the child
 * @return The child
 */
static ecs_entity_t box_portal_feed_child(
    ecs_world_t *world,
    ecs_entity_t parent,
    const char *name)
{
    return ecs_entity(world, { .name = name, .parent = parent });
}

/** Get the entities of the feed of a warp end, made the first time.
 *
 * The screen shows the texture by the position on the window, without shadows or collision. It
 * is a quad placed by box_portal_feed_screen, unless the end already has a warp_screen of its
 * own, such as a disc for a round opening: that one keeps its shape and place.
 *
 * The Surface has its texture, its camera and its view, which takes the settings of the window
 * view without its effects.
 *
 * @param world The world
 * @param p The warp end
 * @param viewer The window view
 * @param out Receives the entities
 */
static void box_portal_feed_get(
    ecs_world_t *world,
    const box_portal_portal_t *p,
    const box_portal_viewer_t *viewer,
    box_portal_feed_t *out)
{
    ecs_entity_t view = 0;
    View settings = *viewer->view;
    bool exists = ecs_lookup_child(world, p->entity, "warp_feed") != 0;
    bool own = ecs_lookup_child(world, p->entity, "warp_screen") != 0;

    out->surface = box_portal_feed_child(world, p->entity, "warp_feed");
    out->texture = box_portal_feed_child(world, out->surface, "texture");
    out->camera = box_portal_feed_child(world, out->surface, "camera");
    out->screen = box_portal_feed_child(world, p->entity, "warp_screen");

    if (!exists) {
        view = box_portal_feed_child(world, out->surface, "view");
        settings.camera = out->camera;
        settings.effects = (ecs_vec_t){0};
        settings.debug = (ViewDebug){0};
        settings.order = 0;
        ecs_set_ptr(world, view, View, &settings);

        ecs_add(world, out->camera, ManualTransform);
        ecs_add(world, out->camera, PortalFeedEye);
        ecs_set_ptr(world, out->camera, Camera, &viewer->camera);
        ecs_set_ptr(world, out->camera, WorldTransform, &viewer->transform);

        if (!own) {
            ecs_add(world, out->screen, ManualTransform);
            ecs_set(world, out->screen, WorldTransform, {0});
            ecs_set(world, out->screen, Quad, {p->width, p->height});
        }

        ecs_add(world, out->screen, SpatialIgnore);
        ecs_add(world, out->screen, NoShadow);
        ecs_set(world, out->screen, Rgb, {0, 0, 0});
        ecs_set(world, out->screen, Emissive, {.strength = 1, .color = {255, 255, 255}});
        ecs_set(world, out->screen, PbrTextures, {.emissive = out->texture});
        ecs_set(world, out->screen, TextureMapping, {.mode = MappingScreen, .size = 1});
    }
}

/** Place the screen of a warp end on its portal, facing out of its front. While the eye of the
 * window view is within BOX_PORTAL_FEED_BEHIND near distances of the opening, the screen stands
 * that far behind it; further off it stays on the opening, flush with its frame.
 *
 * The screen shows the feed by the position on the window, so standing back changes nothing an
 * eye sees through the opening.
 *
 * A screen of the scene's own (no ManualTransform) stays where the scene put it.
 *
 * @param world The world
 * @param p The warp end
 * @param viewer The window view
 * @param screen The screen
 */
static void box_portal_feed_screen(
    ecs_world_t *world,
    const box_portal_portal_t *p,
    const box_portal_viewer_t *viewer,
    ecs_entity_t screen)
{
    WorldTransform t = {0};
    const WorldTransform *was = ecs_get(world, screen, WorldTransform);
    double behind = (double)(BOX_PORTAL_FEED_BEHIND * viewer->camera.near_);
    double side = (double)p->d;
    int32_t i;

    if (!ecs_has(world, screen, ManualTransform)) {
        goto done;
    }

    for (i = 0; i < 3; i ++) {
        side += (double)p->normal[i] * viewer->transform.position[i];
    }

    if (fabs(side) >= behind) {
        behind = 0;
    }

    for (i = 0; i < 3; i ++) {
        t.position[i] = p->origin[i] + (double)p->normal[i] * behind;
    }

    glm_vec3_copy(ECS_CONST_CAST(float*, p->up), t.basis[1]);
    glm_vec3_negate_to(ECS_CONST_CAST(float*, p->normal), t.basis[2]);
    glm_vec3_cross(t.basis[1], t.basis[2], t.basis[0]);

    if (!was || memcmp(was, &t, sizeof(WorldTransform))) {
        ecs_set_ptr(world, screen, WorldTransform, &t);
    }
done:
    return;
}

/** Size the Surface of a feed to the window view, so the screen shows one texel per pixel, and
 * pause it while the warp is shut. Written only when it changes, as a change of the
 * Surface makes its target again.
 *
 * @param world The world
 * @param p The warp end
 * @param viewer The window view
 * @param feed The feed
 */
static void box_portal_feed_surface(
    ecs_world_t *world,
    const box_portal_portal_t *p,
    const box_portal_viewer_t *viewer,
    const box_portal_feed_t *feed)
{
    const Surface *was = ecs_get(world, feed->surface, Surface);
    const SurfaceSchedule *schedule = ecs_get(world, feed->surface, SurfaceSchedule);
    int32_t height = (int32_t)viewer->height;
    int32_t width = (int32_t)roundf((float)height * viewer->aspect);
    bool paused = p->open <= BOX_PORTAL_SHUT;

    if (!was || was->width != width || was->height != height) {
        ecs_set(world, feed->surface, Surface, {
            .width = width,
            .height = height,
            .resolution_scale = 1,
            .pixel_ratio = 1,
            .texture = feed->texture,
            .view_root = feed->surface
        });
    }

    if (!schedule || schedule->paused != paused) {
        ecs_set(world, feed->surface, SurfaceSchedule, {
            .seen = feed->screen,
            .radius = 0.5f * sqrtf(p->width * p->width + p->height * p->height),
            .paused = paused
        });
    }
}

/** Place the camera of a feed where the warp takes the camera of the window view, in the sector
 * the warp leads to, with its field of view.
 *
 * It clips at the far end (PortalFeedClip), so nothing that stands between it and that end
 * shows; the render makes the plane its oblique near plane.
 *
 * Nearer the far end than its near distance, as when the eye is about to cross, it does not clip:
 * an oblique plane inside the near plane leaves the feed empty (only the sky), and the near plane
 * already cuts what stands in between.
 *
 * @param world The world
 * @param index The index
 * @param p The warp end
 * @param viewer The window view
 * @param camera The camera of the feed
 */
static void box_portal_feed_camera(
    ecs_world_t *world,
    const box_portal_index_t *index,
    const box_portal_portal_t *p,
    const box_portal_viewer_t *viewer,
    ecs_entity_t camera)
{
    const box_portal_portal_t *far = ecs_vec_get_t(&index->portals, box_portal_portal_t,
        p->link);
    ecs_entity_t sector = ecs_vec_get_t(&index->sector->sectors, box_sector_t, far->front)->entity;
    const Camera *was = ecs_get(world, camera, Camera);
    const PortalFeedClip *clipped = ecs_get(world, camera, PortalFeedClip);
    Camera lens = viewer->camera;
    WorldTransform t = {0};
    PortalFeedClip clip = {0};
    double behind = 0;
    bool clips = false;
    int32_t i;

    box_portal_warp_point(&p->warp, viewer->transform.position, t.position);
    for (i = 0; i < 3; i ++) {
        box_portal_warp_vector(&p->warp, viewer->transform.basis[i], t.basis[i]);
    }

    lens.aspect_ratio = 0;
    ecs_set_ptr(world, camera, WorldTransform, &t);

    if (!was || was->fov != lens.fov || was->near_ != lens.near_ || was->far_ != lens.far_ ||
        was->aspect_ratio != 0)
    {
        ecs_set_ptr(world, camera, Camera, &lens);
    }

    clips = box_portal_warp_clip(far, t.position, clip.plane);
    behind = -clip.plane[3];
    for (i = 0; i < 3; i ++) {
        behind -= clip.plane[i] * t.position[i];
    }

    if (!clips || behind < (double)lens.near_) {
        if (clipped) {
            ecs_remove(world, camera, PortalFeedClip);
        }
    } else if (!clipped || memcmp(clipped, &clip, sizeof(PortalFeedClip))) {
        ecs_set_ptr(world, camera, PortalFeedClip, &clip);
    }

    if (sector && !ecs_has_pair(world, camera, InSector, sector)) {
        ecs_add_pair(world, camera, InSector, sector);
    } else if (!sector && ecs_has_pair(world, camera, InSector, EcsWildcard)) {
        ecs_remove_pair(world, camera, InSector, EcsWildcard);
    }
}

/** Delete the feeds of the ends that are no longer warps (their link was taken back), so their
 * screens do not show a stale picture on the opening and their Surfaces stop rendering. A feed
 * camera carries PortalFeedEye; its end is the parent of its warp_feed.
 *
 * A screen of the scene's own stays, without the feed's texture: it shows its own color.
 *
 * shortcut: at most 16 ends a frame, the rest go in the frames after; raise it for more.
 *
 * @param world The world
 * @param portals The portals of the index
 * @param count Their count
 */
static void box_portal_feed_prune(
    ecs_world_t *world,
    const box_portal_portal_t *portals,
    int32_t count)
{
    ecs_entity_t stale[16];
    int32_t i, j, found = 0;
    ecs_iter_t it = ecs_each(world, PortalFeedEye);

    while (ecs_each_next(&it)) {
        for (i = 0; i < it.count && found < 16; i ++) {
            ecs_entity_t feed = ecs_get_parent(world, it.entities[i]);
            ecs_entity_t end = feed ? ecs_get_parent(world, feed) : 0;
            bool linked = false;

            for (j = 0; j < count && !linked; j ++) {
                linked = portals[j].entity == end && portals[j].link >= 0;
            }

            if (end && !linked) {
                stale[found ++] = end;
            }
        }
    }

    for (i = 0; i < found; i ++) {
        ecs_entity_t screen = ecs_lookup_child(world, stale[i], "warp_screen");

        ecs_delete(world, ecs_lookup_child(world, stale[i], "warp_feed"));

        if (screen && ecs_has(world, screen, ManualTransform)) {
            ecs_delete(world, screen);
        } else if (screen) {
            ecs_remove(world, screen, PbrTextures);
            ecs_remove(world, screen, Emissive);
            ecs_remove(world, screen, TextureMapping);
        }
    }
}

/** Keep the feeds of the warps: make them, place their screens and cameras, size and pause
 * them.
 *
 * @param it The iterator
 */
static void BoxPortalFeeds(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    const box_portal_index_t *index = NULL;
    const box_portal_portal_t *portals = NULL;
    box_portal_viewer_t viewer;
    int32_t i, count = 0, warps = 0;

    index = ecs_id(Surface) && ecs_id(PbrTextures) ? box_portal_index(world) : NULL;
    portals = index ? ecs_vec_first_t(&index->portals, box_portal_portal_t) : NULL;
    count = index ? ecs_vec_count(&index->portals) : 0;

    for (i = 0; i < count; i ++) {
        warps += portals[i].link >= 0;
    }

    if (box_portal_warp_direct() || !warps || !box_portal_feed_viewer(world, &viewer)) {
        goto done;
    }

    for (i = 0; i < count; i ++) {
        const box_portal_portal_t *p = &portals[i];
        box_portal_feed_t feed;

        if (p->link < 0) {
            continue;
        }

        box_portal_feed_get(world, p, &viewer, &feed);
        box_portal_feed_screen(world, p, &viewer, feed.screen);
        box_portal_feed_surface(world, p, &viewer, &feed);
        box_portal_feed_camera(world, index, p, &viewer, feed.camera);
    }
done:
    if (index) {
        box_portal_feed_prune(world, portals, count);
    }
}

void box_portal_feeds_import(
    ecs_world_t *world)
{
    ECS_TAG_DEFINE(world, PortalFeedEye);
    ECS_COMPONENT_DEFINE(world, PortalFeedClip);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "WarpFeeds" }),
        .phase = EcsPreStore,
        .run = BoxPortalFeeds,
        .immediate = true
    });
}
