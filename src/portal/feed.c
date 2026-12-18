/**
 * @file portal/feed.c
 * @brief The feed of each end of a warp: a screen on the portal that shows, with MappingScreen,
 * what a camera sees from where the warp takes the camera of the window view
 * (box_portal_warp_point and box_portal_warp_vector), in the space the warp leads to.
 */

#include "portal.h"

ECS_TAG_DECLARE(PortalFeedEye);

/** Tallest feed in pixels: a taller window renders its feeds at this height */
#define BOX_PORTAL_FEED_HEIGHT (1024.0f)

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
 * The screen is a quad that shows the texture by the position on the window, without shadows or
 * collision. The Surface has its texture, its camera and its view, which takes the settings of
 * the window view without its effects.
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

        ecs_add(world, out->screen, ManualTransform);
        ecs_add(world, out->screen, SpatialIgnore);
        ecs_add(world, out->screen, NoShadow);
        ecs_set(world, out->screen, WorldTransform, {0});
        ecs_set(world, out->screen, Quad, {p->width, p->height});
        ecs_set(world, out->screen, Rgb, {0, 0, 0});
        ecs_set(world, out->screen, Emissive, {.strength = 1, .color = {255, 255, 255}});
        ecs_set(world, out->screen, PbrTextures, {.emissive = out->texture});
        ecs_set(world, out->screen, TextureMapping, {.mode = MappingScreen, .size = 1});
    }
}

/** Place the screen of a warp end on its portal, facing out of its front.
 *
 * @param world The world
 * @param p The warp end
 * @param screen The screen
 */
static void box_portal_feed_screen(
    ecs_world_t *world,
    const box_portal_portal_t *p,
    ecs_entity_t screen)
{
    WorldTransform t = {0};
    const WorldTransform *was = ecs_get(world, screen, WorldTransform);
    int32_t i;

    for (i = 0; i < 3; i ++) {
        t.position[i] = p->origin[i];
    }

    glm_vec3_copy(ECS_CONST_CAST(float*, p->up), t.basis[1]);
    glm_vec3_negate_to(ECS_CONST_CAST(float*, p->normal), t.basis[2]);
    glm_vec3_cross(t.basis[1], t.basis[2], t.basis[0]);

    if (!was || memcmp(was, &t, sizeof(WorldTransform))) {
        ecs_set_ptr(world, screen, WorldTransform, &t);
    }
}

/** Size the Surface of a feed to the aspect of the window view, at most BOX_PORTAL_FEED_HEIGHT
 * tall, and pause it while the warp is shut. Written only when it changes, as a change of the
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
    int32_t height = (int32_t)glm_min(viewer->height, BOX_PORTAL_FEED_HEIGHT);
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

/** Place the camera of a feed where the warp takes the camera of the window view, in the space
 * the warp leads to, with its field of view.
 *
 * Its near plane moves out to the nearest corner of the far end, which cuts most of what stands
 * behind that end and keeps the projection of x and y.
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
    ecs_entity_t space = ecs_vec_get_t(&index->spaces, box_portal_space_t, far->front)->entity;
    const Camera *was = ecs_get(world, camera, Camera);
    Camera lens = viewer->camera;
    WorldTransform t = {0};
    float nearest = FLT_MAX;
    vec3 eye, forward, offset;
    int32_t i;

    box_portal_warp_point(&p->warp, viewer->transform.position, t.position);
    for (i = 0; i < 3; i ++) {
        box_portal_warp_vector(&p->warp, viewer->transform.basis[i], t.basis[i]);
        eye[i] = (float)t.position[i];
    }

    glm_vec3_normalize_to(t.basis[2], forward);
    glm_vec3_negate(forward);
    for (i = 0; i < 4; i ++) {
        glm_vec3_sub(ECS_CONST_CAST(float*, far->verts[i]), eye, offset);
        nearest = glm_min(nearest, glm_vec3_dot(offset, forward));
    }

    lens.near_ = glm_max(lens.near_, nearest);
    lens.aspect_ratio = 0;
    ecs_set_ptr(world, camera, WorldTransform, &t);

    if (!was || was->fov != lens.fov || was->near_ != lens.near_ || was->far_ != lens.far_ ||
        was->aspect_ratio != 0)
    {
        ecs_set_ptr(world, camera, Camera, &lens);
    }

    if (space && !ecs_has_pair(world, camera, InSpace, space)) {
        ecs_add_pair(world, camera, InSpace, space);
    } else if (!space && ecs_has_pair(world, camera, InSpace, EcsWildcard)) {
        ecs_remove_pair(world, camera, InSpace, EcsWildcard);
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

    if (!warps || !box_portal_feed_viewer(world, &viewer)) {
        goto done;
    }

    for (i = 0; i < count; i ++) {
        const box_portal_portal_t *p = &portals[i];
        box_portal_feed_t feed;

        if (p->link < 0) {
            continue;
        }

        box_portal_feed_get(world, p, &viewer, &feed);
        box_portal_feed_screen(world, p, feed.screen);
        box_portal_feed_surface(world, p, &viewer, &feed);
        box_portal_feed_camera(world, index, p, &viewer, feed.camera);
    }
done:
    return;
}

void box_portal_feeds_import(
    ecs_world_t *world)
{
    ECS_TAG_DEFINE(world, PortalFeedEye);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "WarpFeeds" }),
        .phase = EcsPreStore,
        .run = BoxPortalFeeds,
        .immediate = true
    });
}
