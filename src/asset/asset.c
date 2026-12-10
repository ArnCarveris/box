/**
 * @file asset/asset.c
 * @brief Registers the box.asset module: the declarations of the script files of a project and
 * the previews of its templates and prefabs.
 */

#define BOX_ASSET_IMPL
#include "asset.h"

void BoxAssetImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxAsset);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxApp);
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxView);
    ECS_IMPORT(world, BoxLight);
    ECS_IMPORT(world, BoxTexture);
    ECS_IMPORT(world, BoxRender);
    ECS_IMPORT(world, BoxSurface);

    ecs_set_name_prefix(world, "Asset");
    ECS_META_COMPONENT(world, AssetProp);
    box_owned_hooks(world, AssetProp, BOX_OWNED_STR(AssetProp, name),
        BOX_OWNED_STR(AssetProp, type), BOX_OWNED_STR(AssetProp, value));
    ECS_META_COMPONENT(world, AssetDeclaration);
    box_owned_hooks(world, AssetDeclaration, BOX_OWNED_STR(AssetDeclaration, name),
        BOX_OWNED_STR(AssetDeclaration, path), BOX_OWNED_STR(AssetDeclaration, kind),
        BOX_OWNED_STR(AssetDeclaration, file), BOX_OWNED_STR(AssetDeclaration, base),
        BOX_OWNED_VEC_OF(AssetDeclaration, props, AssetProp));
    ECS_META_COMPONENT(world, AssetPreview);
    box_owned_hooks(world, AssetPreview, BOX_OWNED_STR(AssetPreview, file),
        BOX_OWNED_STR(AssetPreview, path));
    ecs_set_name_prefix(world, NULL);

    box_asset_declarations_init(world);
    box_asset_preview_init(world);
}
