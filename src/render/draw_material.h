/**
 * @file render/draw_material.h
 * @brief Material records of the draws: the per-slot records and streams (batch_material.c) and the
 * shared material table (materials.c).
 */

#ifndef BOX_RENDER_DRAW_MATERIAL_H
#define BOX_RENDER_DRAW_MATERIAL_H

#include "draw.h"
#include "packet_material.h"
#include "packet_texture_graph.h"

/** Fit texture repeats to the transformed bounds of a mesh.
 *
 * @param world The world
 * @param e Entity to inspect
 * @param transform World transform
 * @param out Receives the texture fit
 * @return Whether a fit was computed
 */
bool box_draws_texture_fit(
    const ecs_world_t *world,
    ecs_entity_t e,
    const WorldTransform *transform,
    TextureFit *out);

/** Retain or update a shared material slot.
 *
 * @param d Draw extraction state
 * @param e Material source
 * @param old Previously retained slot
 * @param record Packed material
 * @return Material identifier
 */
uint32_t box_draws_material_shared(
    box_render_draws_t *d,
    ecs_entity_t e,
    uint32_t old,
    const box_render_material_t *record);

/** Release a reference to a material slot.
 *
 * @param m Material table
 * @param slot Slot index
 */
void box_materials_drop(
    box_draw_materials_t *m,
    uint32_t slot);

/** Fill the conversion tables of the instance data, once per process.
 */
void box_draws_tables_init(void);

/** Get the transform of a slot relative to its texture frame.
 *
 * @param b The batch
 * @param slot The slot
 * @return The relative transform, NULL for a batch that is not a frame batch
 */
box_render_transform_t* box_draws_slot_frame(
    box_draw_batch_t *b,
    int32_t slot);

/** Check whether a 3D shape is transmissive by a Distortion its features enable
 * (BOX_RENDER_FEATURE_DISTORTION): it has or inherits one, or fades out a removed one with
 * on_remove, which keeps it transmissive until the fade ends.
 *
 * @param world The world
 * @param e The entity
 * @param features The features of its MeshShader, or the feature to ask for one
 * @return Whether it draws over the snapshot for its Distortion
 */
bool box_draws_distorted(
    const ecs_world_t *world,
    ecs_entity_t e,
    uint32_t features);

/** Check whether an entity is a Terrain, whose tiles draw with the terrain shader.
 *
 * @param world The world
 * @param e The entity
 * @return Whether it has a Terrain
 */
bool box_draws_terrain(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the parallax feature a 3D shape needs of its mesh shader: BOX_RENDER_FEATURE_PARALLAX
 * for a ParallaxOcclusion with a PbrTextures.height map, unless the shape is transmissive or has
 * a TextureBlend, which ignore it.
 *
 * @param world The world
 * @param e The entity
 * @param request The other features the shape needs
 * @return The feature, 0 for none
 */
uint32_t box_draws_parallax_request(
    const ecs_world_t *world,
    ecs_entity_t e,
    uint32_t request);

/** Get the shading features a 3D shape needs of its mesh shader.
 *
 * BOX_RENDER_FEATURE_SHEEN, CLEAR_COAT, ANISOTROPY, DIFFUSE_TRANSMISSION and FRESNEL for the
 * components it has or fades out with on_remove, so the fade renders with the same shader,
 * TRIPLANAR for a TextureMapping with a blend and PLANAR for a PlanarReflection.
 *
 * @param world The world
 * @param d The state
 * @param e The entity
 * @return The features
 */
uint32_t box_draws_shading_request(
    const ecs_world_t *world,
    const box_render_draws_t *d,
    ecs_entity_t e);

/** Look up the texture frame and the mapping mode of a shape, which its frame record is written
 * from until the shape or its ancestors change.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the frame and the mode, live false
 */
void box_draws_frame_src(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_draw_frame_src_t *out);

/** Get the world transform of a texture frame and its inverse, computed once per extract.
 *
 * @param world The world
 * @param d The state
 * @param frame The texture frame
 * @return The pose, valid false when the frame has no world transform that inverts
 */
const box_draw_frame_pose_t* box_draws_frame_pose(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t frame);

/** Write the frame record of a shape from its texture frame: for a MappingObject material the
 * model record with the scale of the frame divided out, else the model record relative to the
 * frame, or the model record itself when the frame has no world transform that inverts.
 *
 * @param world The world
 * @param d The state
 * @param src The texture frame and the mapping mode of the shape
 * @param out The record
 * @param model The model matrix of the instance (box_draws_transform)
 */
void box_draws_frame_record(
    const ecs_world_t *world,
    box_render_draws_t *d,
    const box_draw_frame_src_t *src,
    box_render_transform_t *out,
    const box_render_transform_t *model);

/** Get the texture frame of the frame record of a slot of a frame batch.
 *
 * @param b The batch
 * @param slot The slot
 * @return The frame source, NULL for a batch that is not a frame batch
 */
box_draw_frame_src_t* box_draws_slot_frame_src(
    box_draw_batch_t *b,
    int32_t slot);

/** Write the transform of a shape: the rows of its model matrix with the instance scale.
 *
 * @param out The transform
 * @param transform World transform of the entity
 * @param shape Mesh and instance scale of the entity
 */
void box_draws_transform(
    box_render_transform_t *out,
    const WorldTransform *transform,
    const ShapeMesh *shape);

/** Write the surface parameters of a shape, zero for a plain mesh.
 *
 * @param out The surface
 * @param shape Surface of the entity, NULL for none
 */
void box_draws_surface(
    box_render_surface_t *out,
    const ShapeSurface *shape);

/** Write the material of a 2D shape or glyph into its instance data.
 *
 * The base color is mixed toward the tints of the ancestors and then of the shape in display
 * encoding, then it and the emission are converted to linear light.
 *
 * The alpha is the opacity of the shape times that of its ancestors. Color and alpha are stored
 * as unorm16x4 (box_draws_color_pack); the clip index goes into ids[0].
 *
 * @param out The shading
 * @param material Material components of the entity
 */
void box_draws_material(
    box_render_shading_t *out,
    const box_draw_material_t *material);

/** Write a display encoded color mixed toward the tints of a shape as linear light: those of
 * its ancestors and then its own, as its base and border color are.
 *
 * @param out Three floats receiving the color
 * @param color The color, display encoded, three channels
 * @param material Material components of the entity, of which inherited and tint are read
 */
void box_draws_tinted(
    float *out,
    const uint8_t *color,
    const box_draw_material_t *material);

/** Pack a linear color and alpha into the color of a 2D shading as unorm16x4: r | g << 16,
 * b | a << 16, each channel clamped to 0..1.
 *
 * @param out Two words receiving the packed color
 * @param color The color, r, g, b, a
 */
void box_draws_color_pack(
    uint32_t *out,
    const float *color);

/** Pack the material components of the owner of a slot into its record of the material table.
 *
 * It holds the display encoded base color (default without Rgb), metallic, roughness, emission,
 * texture transform and AlphaCutoff clamped as the shading was, then the Transmission and the other
 * lobes, 0 without their component. Opacity, tints and the 2D shape are not packed.
 *
 * A Distortion without Water packs strength, frequency and phase, plus a transmission factor of 1
 * without Transmission. A Water packs WaterCaustics in its unused Fresnel words and a ripple
 * offset that stays continuous as shaders wrap the origin to BOX_RENDER_WATER_ORIGIN_PERIOD.
 *
 * @param out The record
 * @param material Material components of the owner
 */
void box_draws_material_pack(
    box_render_material_t *out,
    const box_draw_material_t *material);

/** Get the material components a slot of the material table is packed from: those its owner
 * owns or inherits.
 *
 * @param world The world
 * @param owner The owner, 0 for the default material
 * @param time Total render time the TextureScroll offsets are computed at
 * @param out Receives the material
 */
void box_draws_material_of(
    const ecs_world_t *world,
    ecs_entity_t owner,
    double time,
    box_draw_material_t *out);

/** Phase of the noise of a Distortion at a time: speed times time wrapped to [0, 1) in double
 * precision, the period over which the noise of mesh.wgsl repeats in time.
 *
 * @param speed Distortion.speed, features per second
 * @param time Total render time
 * @return The phase, 0 for a speed or time that is not finite
 */
float box_draws_distortion_phase(
    float speed,
    double time);

/** Phase of the shore waves of a Water at a time: time over Water.shore_period wrapped to
 * [0, 1) in double precision, so it stays precise however long the render runs.
 *
 * @param period Water.shore_period, seconds
 * @param time Total render time
 * @return The phase, 0 for a period that is not positive and finite or a time that is not finite
 */
float box_draws_water_shore_phase(
    float period,
    double time);

/** Phase of the two phase flow mapping of WaterFlow.textures at a time: time over
 * BOX_RENDER_WATER_FLOW_PERIOD wrapped to [0, 1) in double precision.
 *
 * @param time Total render time
 * @return The phase, 0 for a time that is not finite
 */
float box_draws_water_flow_phase(
    double time);

/** Compute the offsets of a TextureScroll at a time: velocity times time per axis in double
 * precision, wrapped to 0..2 and kept positive, so WrapMirror tiles stay continuous. A velocity
 * that is not finite does not move.
 *
 * @param scroll The component, NULL for none
 * @param time Total render time
 * @param out Receives the u and v offsets of every layer, then the u and v offsets the normal
 *        map adds on top, all 0 without a TextureScroll
 */
void box_draws_texture_scroll(
    const TextureScroll *scroll,
    double time,
    float *out);

/** Get the offset in the packet data of a record of the material table that the last send
 * uploaded.
 *
 * @param d The state
 * @param slot The slot
 * @param frame Frame of the packet
 * @param out Receives the offset
 * @return Whether the send of that packet uploaded the slot
 */
bool box_draws_material_data(
    const box_render_draws_t *d,
    uint32_t slot,
    int64_t frame,
    uint32_t *out);

/** Write the shading of a mesh instance: the slot of its material, the tints of its ancestors
 * composed with its own Tint, and its alpha.
 *
 * @param out The shading
 * @param id Slot of the material table the instance renders with
 * @param material Material components of the entity, of which the tints, the opacity and the
 * fade are read
 */
void box_draws_mesh_shading(
    box_render_mesh_shading_t *out,
    uint32_t id,
    const box_draw_material_t *material);

/** Resolve the blend mode a shape draws with: Opaque turns into AlphaBlend below alpha 1,
 * unless the shape is alpha tested, which keeps it in the opaque pass.
 *
 * @param mode The BlendMode of the shape, NULL for Opaque
 * @param alpha The resolved alpha of the shape
 * @param cutout Whether the shape is alpha tested (box_draws_cutout)
 * @return The blend mode
 */
uint8_t box_draws_blend(
    const BlendMode *mode,
    float alpha,
    bool cutout);

/** Check whether a shape is alpha tested: a 3D shape with AlphaCutoff.
 *
 * @param cutoff The AlphaCutoff of the shape, NULL for none
 * @param shape2d The resolved 2D shape, NULL for a 3D shape
 * @return Whether its fragments are tested against the cutoff
 */
bool box_draws_cutout(
    const AlphaCutoff *cutoff,
    const Shape2D *shape2d);

/** Check whether a shape is alpha tested in its scene: box_draws_cutout or a 3D shape with a
 * VertexReveal, which discards in the alpha tested path, only when features has
 * BOX_RENDER_FEATURE_ALPHA_CUTOUT.
 *
 * @param cutoff The AlphaCutoff of the shape, NULL for none
 * @param reveal The VertexReveal of the shape, NULL for none
 * @param shape2d The resolved 2D shape, NULL for a 3D shape
 * @param features Features of the MeshShader of a 3D shape, or the ones it asks for
 * @return Whether its fragments are tested against the cutoff
 */
bool box_draws_scene_cutout(
    const AlphaCutoff *cutoff,
    const VertexReveal *reveal,
    const Shape2D *shape2d,
    uint32_t features);

/** Resolve the blend mode a shape draws with in its scene: box_draws_blend, Opaque for a 3D
 * shape whose features lack BOX_RENDER_FEATURE_BLEND_MODES.
 *
 * @param mode The BlendMode of the shape, NULL for Opaque
 * @param alpha The resolved alpha of the shape
 * @param cutout Whether the shape is alpha tested (box_draws_scene_cutout)
 * @param shape2d The resolved 2D shape, NULL for a 3D shape
 * @param features Features of the MeshShader of a 3D shape, or the ones it asks for
 * @return The blend mode
 */
uint8_t box_draws_scene_blend(
    const BlendMode *mode,
    float alpha,
    bool cutout,
    const Shape2D *shape2d,
    uint32_t features);

/** Get the resolved alpha of a shape.
 *
 * @param material Material components of the entity
 * @return The opacity of the shape times the opacity of its ancestors, clamped to 0..1
 */
float box_draws_alpha(
    const box_draw_material_t *material);

/** Resolve the DrawRange of a shape: its own, inherited from a prefab, or else that of its
 * nearest ChildOf ancestor that has one. A near or far that is not positive is none, and so is
 * the fade without either.
 *
 * At an instance with a card (box_draws_card_range) the range ends where the card starts, as
 * it does for a placed part of a prefab with cards (box_render_draws_t.placed_impostor).
 *
 * @param world The world
 * @param d The state, NULL without the draw extract
 * @param e The entity
 * @param out Receives near, far and fade, all 0 without a DrawRange
 * @param key Receives the range settings used by the batch
 * @return Whether the shape has a near or a far distance
 */
bool box_draws_resolve_range(
    const ecs_world_t *world,
    const box_render_draws_t *d,
    ecs_entity_t e,
    float *out,
    box_draw_key_t *key);

/** Resolve the drawing range of an entity.
 *
 * @param world The world
 * @param d Draw extraction state
 * @param e Entity to inspect
 * @param out Destination
 * @return Whether a range applies
 */
static inline bool box_draws_range(
    const ecs_world_t *world,
    const box_render_draws_t *d,
    ecs_entity_t e,
    float *out)
{
    box_draw_key_t key;

    return box_draws_resolve_range(world, d, e, out, &key);
}

/** Initialize the material table with its default slot 0.
 *
 * @param d The state
 */
void box_draws_materials_init(
    box_render_draws_t *d);

/** Release the material table.
 *
 * @param d The state
 */
void box_draws_materials_fini(
    box_render_draws_t *d);

/** Forget the table buffer the backend had, so it is created and uploaded again.
 *
 * @param d The state
 */
void box_draws_materials_reset(
    box_render_draws_t *d);

/** Register the observers that hand out and free the slots of the material table and pack them
 * again, or hash the material of their owners again, when a material component of their owner,
 * or one they inherit, changes.
 *
 * A prefab gets a private slot when it gets its MaterialId, a mesh shape that owns one takes a
 * slot in the extract (box_draws_material_id). A private slot is freed when its owner loses its
 * MaterialId or is deleted, a shared slot with its last owner.
 *
 * @param world The world
 */
void box_draws_materials_observers(
    ecs_world_t *world);

/** Get the slot of the material table an entity renders with.
 *
 * A mesh shape that owns a MaterialId renders with the shared slot of its material, which it
 * takes or creates when it has none or its material changed since, or with a private slot in a
 * DynamicMaterial batch, with a TextureScroll or while a material transition runs.
 *
 * Any other entity renders with the MaterialId it inherits, or slot 0, and gives back an own
 * slot it had. A slot past what the binding holds is logged once and renders as slot 0.
 *
 * @param world The world
 * @param d The state
 * @param e The entity
 * @param mesh Whether the entity is drawn by the mesh pipeline
 * @param dynamic Whether the entity is in a DynamicMaterial batch, which packs its record every
 * frame: its private slot is marked to pack again
 * @return The slot
 */
uint32_t box_draws_material_id(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e,
    bool mesh,
    bool dynamic);

/** Give back the own slot of an entity that stops being a mesh shape, or its share of a shared
 * slot, not the slot of a prefab.
 *
 * @param world The world
 * @param d The state
 * @param e The entity
 */
void box_draws_material_release(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e);

/** Pack every slot whose record moves with the time from its owner again in the next send: the
 * features of a scene changed, which the material of an owner is read with, or the table starts
 * a new epoch.
 *
 * @param d The state
 */
void box_draws_materials_refresh(
    box_render_draws_t *d);

/** Pack the scrolling slot an entity owns from it again in the next send, after it moved in the
 * hierarchy, which may change its scene.
 *
 * @param d The state
 * @param e The entity
 */
void box_draws_material_moved(
    box_render_draws_t *d,
    ecs_entity_t e);

/** Make a material read with box_draws_material_of one the table packs: its time the epoch of
 * the table and the clock of its Wind that of the epoch, as the shader moves the words that
 * change with the time on from there.
 *
 * @param m The table
 * @param material The material
 */
void box_draws_material_epoch(
    const box_draw_materials_t *m,
    box_draw_material_t *material);

/** Pack the private slot an entity owns again in the next send, or hash the material of the
 * owner of a shared slot again in the next box_draws_materials_resolve.
 *
 * @param d The state
 * @param e The entity
 * @return Whether the entity owns a slot
 */
bool box_draws_material_changed(
    box_render_draws_t *d,
    ecs_entity_t e);

/** Check whether an entity owns a slot of the material table, private or shared.
 *
 * @param d The state
 * @param e The entity
 * @return Whether it owns one
 */
bool box_draws_material_owns(
    const box_render_draws_t *d,
    ecs_entity_t e);

/** Give the owner of a slot a private slot for a running material transition, which patches
 * its record by slot, for the extract of this frame.
 *
 * The walk of the active material transitions calls it in every frame the transition runs,
 * before the extract of the batches. A shared slot the owner holds alone turns private in place;
 * else the owner gets a new slot and its sharers keep theirs.
 *
 * The first box_draws_materials_resolve after a frame that did not take the slot returns the
 * owner to a shared slot, unless it is a prefab, in a DynamicMaterial batch or scrolls.
 *
 * @param world The world
 * @param d The state
 * @param e The entity
 * @return Its private slot, UINT32_MAX when it owns no slot
 */
uint32_t box_draws_material_private(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e);

/** Bring the owners of shared slots to the slot of their material at the start of the extract.
 *
 * Hashes the material of each owner whose material changed and returns the owners whose
 * material transition ended to a shared slot. An owner whose slot changes writes its shading.
 *
 * @param world The world
 * @param d The state
 */
void box_draws_materials_resolve(
    ecs_world_t *world,
    box_render_draws_t *d);

/** Add a slot of the material table to shadow_materials while recording shadow regions: its
 * cutoff, VertexReveal or UV transform, which alpha tested casters read, changed.
 *
 * @param d The state
 * @param slot The slot
 */
void box_draws_material_shadow(
    box_render_draws_t *d,
    uint32_t slot);

/** Check whether a slot of the material table is in shadow_materials.
 *
 * @param d The state
 * @param slot The slot
 * @return Whether alpha tested casters of the slot record their regions
 */
bool box_draws_material_shadowed(
    const box_render_draws_t *d,
    uint32_t slot);

/** Empty shadow_materials.
 *
 * @param d The state
 */
void box_draws_material_shadows_clear(
    box_render_draws_t *d);

/** Pack the changed private slots of the material table from their owners and upload the
 * changed slots: merged runs of consecutive slots, or the whole table when its buffer is created.
 *
 * A shared slot uploads the record it was hashed with, a freed slot nothing. While recording
 * shadow regions, the slots whose cutoff or UV transform changed go to shadow_materials.
 *
 * The private slots of TextureScroll owners pack at the packet time every send and upload when
 * they moved; a table without one packs nothing per frame.
 *
 * @param world The world
 * @param d The state
 * @param p The packet
 */
void box_draws_materials_send(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_render_packet_t *p);

/** Write the fields of the draw of a batch that follow its key: its scene, pipeline, shading
 * flags, mesh, textures and sampler wrap.
 *
 * @param d The state
 * @param b The batch
 * @param out The draw
 */
void box_draws_batch_record(
    const box_render_draws_t *d,
    const box_draw_batch_t *b,
    box_render_batch_t *out);

/** Write the texture handles and the sampler wrap of a batch into its draw.
 *
 * @param d The state
 * @param b The batch
 * @param out The draw
 */
void box_draws_batch_textures(
    const box_render_draws_t *d,
    const box_draw_batch_t *b,
    box_render_batch_t *out);

/** Get the texture handle a layer of a batch samples a texture entity through: its image, or
 * the image of the surface that renders into it.
 *
 * @param d The state
 * @param e The texture entity, 0 for none
 * @return The handle, 0 while the entity has no image
 */
uint32_t box_draws_texture_handle(
    const box_render_draws_t *d,
    ecs_entity_t e);

/** Write a TileTerrain into the blend record of its batch: its grid as the mask and the
 * albedo, ORM and normal atlases of each kind as a layer.
 *
 * @param d The state
 * @param e The terrain entity
 * @param terrain Its TileTerrain
 * @param r The record, zeroed with default transforms
 */
void box_draws_batch_tiles(
    const box_render_draws_t *d,
    ecs_entity_t e,
    const TileTerrain *terrain,
    box_render_texture_blend_t *r);

/** Pack a TerrainMaterial as the terrain shader reads it.
 *
 * @param material The material, NULL for the defaults
 * @param textures The PbrTextures of the material entity, NULL for none
 * @param out Receives the record
 */
void box_render_terrain_material_pack(
    const TerrainMaterial *material,
    const PbrTextures *textures,
    box_render_terrain_material_t *out);

/** Write the palette of a Terrain with a biome into the blend record of its batch: the albedo,
 * ORM, normal and height of the material of each slice and its record.
 *
 * @param d The state
 * @param e The terrain entity
 * @param r The record, zeroed with default transforms
 */
void box_draws_batch_palette(
    const box_render_draws_t *d,
    ecs_entity_t e,
    box_render_texture_blend_t *r);

/** Hash the materials used to render terrain.
 *
 * @param world The world
 * @param terrain Terrain entity
 * @return Material hash
 */
uint64_t box_render_terrain_materials(
    const ecs_world_t *world,
    ecs_entity_t terrain);

/** Check whether a batch key has TextureLayers: a layer entity in some slot.
 *
 * @param key The key
 * @return Whether its batch draws with the layers variants
 */
bool box_draws_key_layered(
    const box_draw_key_t *key);

/** Pack the TextureLayers of the layer entities of a binding.
 *
 * Writes the entity, values and texture handles of each layer, read from the layer entities
 * every extract, so a change of a layer (its amount) reaches the binding and the buffer of the
 * layer without a change of the key. A deleted layer or one without TextureLayer does nothing.
 *
 * @param d The state
 * @param layers The layer entities, BOX_RENDER_LAYERS
 * @param r Receives the record
 */
void box_draws_layers_pack(
    const box_render_draws_t *d,
    const ecs_entity_t *layers,
    box_render_texture_layers_t *r);

/** Pack the values of a TextureLayer entity as the mesh shaders read them.
 *
 * @param world The world
 * @param e The layer entity, alive with a TextureLayer
 * @param time Total render time of the frame, which its TextureScroll moves by
 * @param origin Render origin of the frame (box_render_origin), X, Y and Z
 * @param out Receives the values
 */
void box_draws_layer_pack(
    const ecs_world_t *world,
    ecs_entity_t e,
    double time,
    const double *origin,
    box_render_texture_layer_t *out);

#endif
