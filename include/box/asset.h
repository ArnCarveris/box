/**
 * @file box/asset.h
 * @brief The templates and prefabs the script files of a project declare, and their previews.
 *
 * box.asset.declarations lists them from the code of the files, parsed and not evaluated, so
 * a file no scene loads is listed too. A Preview renders one of them on its own into an image.
 */

#ifndef BOX_ASSET_H
#define BOX_ASSET_H

#include "types.h"

#ifdef BOX_ASSET_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Folder next to a script file that holds the images of the previews of its declarations */
#define BOX_ASSET_PREVIEW_DIR "preview_cache"

/** Width and height in pixels of the image of a preview */
#define BOX_ASSET_PREVIEW_SIZE (256)

/** Path of the parent of the preview entities box.asset.preview creates */
#define BOX_ASSET_PREVIEWS "box.asset.previews"

/** A prop of a template, as its declaration writes it */
ECS_STRUCT(AssetProp, {
    char *name;     /**< Name of the prop */
    char *type;     /**< Type as written, empty when the prop has none */
    char *value;    /**< Default value as written, empty when the prop has none */
});

/** A template or prefab a script file declares, as box.asset.declarations lists it */
ECS_STRUCT(AssetDeclaration, {
    char *name;             /**< Name of the template or prefab, the last part of its path */
    char *path;             /**< Path of the entity the file declares */
    char *kind;             /**< "template" or "prefab" */
    char *file;             /**< The script file, as the folder that was listed names it */
    int32_t line;           /**< Line of the declaration in the file (1 based) */
    char *base;             /**< Base template or prefab as written, empty for none */
    ecs_vec(AssetProp) props; /**< The props of a template */
});

/** An image of a template or prefab of a script file on its own, on a texture entity.
 *
 * The engine renders it into a PNG in the BOX_ASSET_PREVIEW_DIR next to the file and gives the
 * entity a TexturePath of that file, so an Image or a material samples the entity as the preview.
 *
 * One that draws nothing but has components of box.material, such as a shared material, is
 * shown on a sphere.
 */
ECS_STRUCT(AssetPreview, {
    char *file;     /**< The script file that declares the template or prefab */
    char *path;     /**< Path of the template or prefab the file declares */
});

/** The progress of a Preview, a LoadStatus written by the engine: ready once its image is
 * loaded, failed with why when the file does not declare it, it does not evaluate, it draws
 * nothing or it has more entities than a preview renders */
typedef LoadStatus AssetPreviewStatus;

/** The component AssetPreviewStatus, script name box.asset.PreviewStatus */
extern ECS_COMPONENT_DECLARE(AssetPreviewStatus);

/** Relationship from an entity that shows a preview to the preview entity, (AssetShows,
 * preview), script name box.asset.Shows. The previews an entity shows render first, and the
 * work of a preview an entity showed and none shows any longer waits until one shows it again.
 */
extern ECS_TAG_DECLARE(AssetShows);

/** List the templates and prefabs a script file, or the script files under a folder, declare.
 *
 * Every .flecs file under the folder and its folders, hidden ones left out, is parsed without
 * evaluating it, from the code of the script the world loaded from it if there is one. A file
 * is parsed again only when its stamp or that code changed since it was last parsed.
 *
 * @param world The world
 * @param folder The script file or the folder
 * @param out Initialized vector of AssetDeclaration that receives the declarations, file by
 * file in order of their paths; the caller owns their strings
 */
void box_asset_declarations(
    ecs_world_t *world,
    const char *folder,
    ecs_vec_t *out);

/** Get the preview entity of a template or prefab of a script file, created when it has none.
 *
 * @param world The world
 * @param file The script file
 * @param path Path of the template or prefab
 * @return The entity, with AssetPreview and AssetPreviewStatus
 */
ecs_entity_t box_asset_preview(
    ecs_world_t *world,
    const char *file,
    const char *path);

/** Register the box.asset module.
 *
 * @param world The world
 */
void BoxAssetImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
