/**
 * @file render/transitions.h
 * @brief Private state of the transition extract, shared by the files of the game thread side:
 * transitions.c and the BoxShadow transitions of transition_box_shadow.c.
 */

#ifndef BOX_RENDER_TRANSITIONS_H
#define BOX_RENDER_TRANSITIONS_H

#include "draw.h"
#include "packet_transition.h"

/** Kind of a field of a transitionable component */
typedef enum box_render_transition_kind_t {
    BOX_RENDER_TRANSITION_F32 = 0,  /**< float, interpolated linearly */
    BOX_RENDER_TRANSITION_U8,       /**< uint8_t, interpolated in float and rounded */
    BOX_RENDER_TRANSITION_F64       /**< double, interpolated linearly in double */
} box_render_transition_kind_t;

/** A field of a transitionable component */
typedef struct box_render_transition_field_t {
    uint16_t offset;                /**< Byte offset in the component */
    uint16_t kind;                  /**< box_render_transition_kind_t */
} box_render_transition_field_t;

/** The extract keeps the per field range of the targets of a component: Position, Rotation
 * and Scale, whose range bounds the world matrices a node renders with, BoxShadow and lights */
#define BOX_RENDER_TRANSITION_RANGED (1u << 0)

/** The component is a value of a slot of the material table */
#define BOX_RENDER_TRANSITION_TABLE (1u << 1)

/** The component is a material lobe that keeps a shape on the mesh shader with its feature while
 * it leaves (box_render_transitions_leaving): Sheen, ClearCoat, SpecularAnisotropy,
 * DiffuseTransmission, Fresnel and Distortion */
#define BOX_RENDER_TRANSITION_LOBE (1u << 2)

/** Removing the component snaps even though it has a neutral value: removal frees a BoxShadow
 * at once, so only adding one animates */
#define BOX_RENDER_TRANSITION_REMOVE_SNAPS (1u << 3)

/** Write the neutral value of a component into a copy of its target: the fields that make it
 * render like not having the component, the others keep the target.
 *
 * @param value The target, packed (box_render_transition_pack), receives the neutral value
 */
typedef void (*box_render_transition_neutral_t)(
    void *value);

/** The description of a transitionable component, the one place that lists what each
 * component is to the extract and the resolver */
typedef struct box_render_transition_layout_t {
    const ecs_entity_t *id;         /**< The component id */
    uint32_t flags;                 /**< BOX_RENDER_TRANSITION_RANGED, _TABLE, _LOBE and
                                     *   _REMOVE_SNAPS */
    box_render_transition_neutral_t neutral; /**< Writes its neutral value, NULL for a
                                     *   component without one, whose on_add and on_remove are
                                     *   ignored */
    int32_t material;               /**< Offset of its value in box_draw_transition_material_t,
                                     *   -1 for a component a material does not have */
    int32_t size;                   /**< Size of the component, at most
                                     *   BOX_RENDER_TRANSITION_VALUE */
    int32_t count;                  /**< Fields */
    box_render_transition_field_t fields[BOX_RENDER_TRANSITION_FIELDS]; /**< The fields */
} box_render_transition_layout_t;

/** Transition of one component of a node on the render thread */
typedef struct box_render_transition_value_t {
    TimingFunction timing_function; /**< Curve */
    TransitionBezier bezier;        /**< Handles of a CubicBezier */
    float delay;                    /**< Seconds the value holds still after the start */
    float duration;                 /**< Seconds from the end of the delay to the target */
    double start;                   /**< World time of the start */
    uint8_t from[BOX_RENDER_TRANSITION_VALUE];    /**< Value at the start */
    uint8_t current[BOX_RENDER_TRANSITION_VALUE]; /**< Value at the time of the last packet */
    uint8_t target[BOX_RENDER_TRANSITION_VALUE];  /**< Value at the end */
} box_render_transition_value_t;

/** A transition node on the render thread, one per entity with Transition */
typedef struct box_render_transition_node_t {
    bool alive;                     /**< A create record made it and no destroy dropped it */
    bool listed;                    /**< The node is in the active list */
    uint32_t present;               /**< 1 << component per component a record set, the
                                     *   components of values */
    uint32_t running;               /**< 1 << component per value whose transition runs */
    int64_t posed;                  /**< Frame of the packet whose pose record set world, so
                                     *   a slot or child of a node without one is skipped */
    mat4 world;                     /**< Rendered world matrix of the node in that packet */
    int64_t faded;                  /**< Frame of the packet whose fade record set the tints
                                     *   and alphas below, so a slot or child of a node without
                                     *   one is skipped */
    float above_add[3];             /**< Composed tints of the ancestors of the node, rendered:
                                     *   the color c becomes c * above_keep + above_add */
    float above_keep;               /**< See above_add */
    float above_alpha;              /**< Product of the rendered opacities of the ancestors */
    float fade_add[3];              /**< Composed tints of the node and its ancestors, rendered,
                                     *   what its descendants inherit */
    float fade_keep;                /**< See fade_add */
    float fade_alpha;               /**< Product of the rendered opacities of the node and its
                                     *   ancestors */
    box_render_transition_value_t *values; /**< A value per bit of present, in the order of
                                     *   box_render_transition_component_t */
    int32_t capacity;               /**< Values the storage of values holds, kept when the node
                                     *   is reset so a reused node does not allocate */
} box_render_transition_node_t;

/** Transition resolver state of the consumer of the packets, not backend state, so it survives
 * a device loss and a new backend */
typedef struct box_render_transition_table_t {
    ecs_vec_t nodes;                /**< box_render_transition_node_t by node id, 0 unused */
    ecs_vec_t active;               /**< uint32_t ids of the nodes with a running transition,
                                     *   its size at least the count of nodes */
} box_render_transition_table_t;

/** Game thread state of the transition extract */
typedef struct box_render_transitions_t box_render_transitions_t;

/** Private tag of the entities a transform transition moves in this frame: an entity with an
 * active transition of Position, Rotation or Scale and its drawn descendants. It keys their
 * slots as dynamic_transform and out of the bakes; the transition extract adds and removes it.
 */
extern ECS_TAG_DECLARE(TransitionTransform);

/** Private tag of the drawn entities whose shading an active transition patches in this
 * frame: the 2D shapes and texts of a material transition, and every drawn shape or text at or
 * below an entity with an active Tint or Opacity transition.
 *
 * It keys their slots as dynamic_material and out of the bakes; the transition extract adds and
 * removes it. A mesh shape of a material transition alone reads the patched material table. */
extern ECS_TAG_DECLARE(TransitionMaterial);

/** Private tag of the drawn entities at or below an entity with an active Opacity transition.
 *
 * Their key is computed as if their alpha were below 1 (box_draws_blend), so they draw in a
 * blended batch and cast no shadow while the transition runs; the transition extract adds and
 * removes it, which rekeys them to the batch of their target at the end. */
extern ECS_TAG_DECLARE(TransitionOpacity);

/** Private tag of the drawn entities whose BoxShadow has an active transition in this frame.
 *
 * It keys the slot of their shadow as dynamic_transform and dynamic_material, and keeps it while
 * the target shadow box has no area; the transition extract adds and removes it, which rekeys
 * the shadow to its static batch at the end. The slot of the shape keeps its key. */
extern ECS_TAG_DECLARE(TransitionBoxShadow);

/** Singleton that owns the state of the transition extract, set by
 * box_render_transitions_init */
typedef struct RenderTransitionState {
    box_render_transitions_t *state; /**< The state */
} RenderTransitionState;

/** Component id of RenderTransitionState */
extern ECS_COMPONENT_DECLARE(RenderTransitionState);

/** A light the transition extract found in this frame whose PointLight or SpotLight runs or
 * leaves, or whose Rgb runs: the light extract keeps it lit and sends a light record for it */
typedef struct box_render_light_transition_t {
    ecs_entity_t entity;    /**< The light entity */
    int32_t kind;           /**< 0 for a directional, 1 for a point and 2 for a spot light */
    bool leaving;           /**< The entity no longer has its light, which renders its way to
                             *   the neutral value of on_remove */
    uint32_t node;          /**< Node whose PointLight or SpotLight the light renders, 0 when
                             *   it renders its target */
    uint32_t rgb_node;      /**< Node whose Rgb the light renders, 0 for its target */
    float range;            /**< Largest range the light can render in this frame: its target
                             *   and the range of the targets since its node was last idle */
    float outer;            /**< Largest outer angle of a spot light, the same way */
    uint8_t value[BOX_RENDER_TRANSITION_VALUE]; /**< Target light, packed: the PointLight or
                             *   SpotLight, of a leaving light the neutral value it renders its
                             *   way to, the DirectionalLight intensity in the first float */
    Rgb rgb;                /**< Target Rgb, white without one */
    bool has_rgb;           /**< The light has an Rgb, owned or inherited */
} box_render_light_transition_t;

/** Get the transition resolver table of a ring, used by the consumer of its packets.
 *
 * @param ring The ring
 * @return The table
 */
box_render_transition_table_t* box_render_ring_transitions(
    box_render_ring_t *ring);

/** Value in kept_material of a drawn entity that keeps TransitionMaterial without a shading */
#define BOX_TRANSITION_UNSHADED UINT32_MAX

/** Components a slot of the material table reads */
#define BOX_TRANSITION_MASK_TABLE \
    box_render_transition_mask(BOX_RENDER_TRANSITION_TABLE)

/** Components the shading of a 2D shape reads: a 2D shape has no alpha test, transmission,
 * coat, anisotropy, sheen, diffuse transmission nor fresnel and its material words hold its
 * shape and its Border, which a Line does not draw */
#define BOX_TRANSITION_MASK_SHAPE \
    ((1u << BOX_RENDER_TRANSITION_RGB) | (1u << BOX_RENDER_TRANSITION_EMISSIVE) | \
     (1u << BOX_RENDER_TRANSITION_TEXTURE_TRANSFORM) | (1u << BOX_RENDER_TRANSITION_BORDER))

/** Components the shading of a glyph reads */
#define BOX_TRANSITION_MASK_GLYPH \
    ((1u << BOX_RENDER_TRANSITION_RGB) | (1u << BOX_RENDER_TRANSITION_EMISSIVE))

/** Components whose change an alpha tested shadow caster reads through the material table */
#define BOX_TRANSITION_MASK_SHADOW \
    ((1u << BOX_RENDER_TRANSITION_ALPHA_CUTOFF) | \
     (1u << BOX_RENDER_TRANSITION_TEXTURE_TRANSFORM))

/** Fields of a component whose range of targets a slot keeps: the three of Position, Rotation
 * and Scale, offset_x, offset_y, blur and spread of BoxShadow, intensity and range of PointLight,
 * intensity, range, inner and outer angle of SpotLight */
#define BOX_TRANSITION_RANGE (4)

/** A transitioned component of an entity, as the extract last sent it */
typedef struct box_transition_slot_t {
    bool present;                   /**< A target was sent and is the value of the node */
    bool leaving;                   /**< The component was removed with on_remove and the node
                                     *   renders its way to the neutral value: present stays set
                                     *   and the node owns the value until it no longer runs */
    bool absent;                    /**< The last extract saw the node with an on_add entry and
                                     *   no value of the component, owned or inherited, so the
                                     *   next value is an add */
    TimingFunction timing_function; /**< Curve of the last start */
    float delay;                    /**< Delay of the last start */
    float duration;                 /**< Duration of the last start */
    double start;                   /**< Time of the last start */
    uint8_t value[BOX_RENDER_TRANSITION_VALUE]; /**< The last target sent */
    float lo[BOX_TRANSITION_RANGE]; /**< Per field minimum of the targets sent since it was
                                     *   last idle, bounding the value it renders: Position,
                                     *   Rotation, Scale, BoxShadow floats and lights only */
    float hi[BOX_TRANSITION_RANGE]; /**< Per field maximum of those targets */
} box_transition_slot_t;

/** Private state of an entity with Transition */
typedef struct box_transition_node_t {
    ecs_entity_t entity;            /**< The entity, 0 for a free node */
    int64_t seen;                   /**< Stamp of the last extract that matched the entity */
    uint32_t live;                  /**< 1 << component per slot that is present, leaving or
                                     *   absent, so the slots of the others are not read */
    uint32_t listed;                /**< 1 << component per valid entry of its Transition when
                                     *   it was last visited, the values whose set it reads */
    double until;                   /**< Latest end of the transitions its slots started, past
                                     *   which none of them runs */
    int32_t active;                 /**< Its index in the active nodes plus 1, 0 when no
                                     *   transition of it runs and no slot leaves */
    uint32_t stored;                /**< 1 << component per slot in slots: the listed and live
                                     *   components of its last visit and the live ones since */
    box_transition_slot_t *slots;   /**< A slot per bit of stored, in the order of
                                     *   box_render_transition_component_t */
} box_transition_node_t;

/** Node id of an entity the transition extract matched, kept on the entity so the extract reads
 * its node without a lookup. A copy has no node yet and instances do not inherit it. */
typedef struct TransitionNode {
    uint32_t id;                    /**< Node id, 0 for none; stale when the node with this id
                                     *   belongs to another entity */
} TransitionNode;

/** Component id of TransitionNode */
extern ECS_COMPONENT_DECLARE(TransitionNode);

/** An entity a transform transition moves in this frame, in the order of the walk: a node
 * before its descendants, so a parent node comes before its child nodes */
typedef struct box_transition_item_t {
    ecs_entity_t entity;            /**< The entity */
    uint32_t node;                  /**< The node that moves it, its own for a node */
    uint32_t parent;                /**< Parent node of a node, 0 for none or a member */
    int32_t up;                     /**< Item of its parent, -1 for a node without parent node */
    bool is_node;                   /**< The entity has an active transition of the walk */
    bool opacity;                   /**< An Opacity transition of its node or a node above runs,
                                     *   for the walk of Tint and Opacity */
} box_transition_item_t;

/** The composed Tint and Opacity of a chain of entities of the walk of Tint and Opacity: a
 * display encoded color c becomes c * tint.keep + tint.add */
typedef struct box_transition_fade_rel_t {
    box_draw_tint_t tint;           /**< Composed tints, applied from the top down */
    float alpha;                    /**< Product of the opacities */
} box_transition_fade_rel_t;

/** A drawn entity whose BoxShadow has an active transition in this frame */
typedef struct box_transition_box_shadow_t {
    ecs_entity_t entity;            /**< The entity */
    uint32_t node;                  /**< Node of the entity */
    uint32_t moving;                /**< Node of a transform transition that moves the entity in
                                     *   this frame, 0 for none */
    mat4 rel;                       /**< The target chain from that node down to the entity */
    int32_t fade;                   /**< Item of the entity in the walk of Tint and Opacity, -1
                                     *   for none */
} box_transition_box_shadow_t;

/** What the entities of a table read for the material walks, resolved once per table: where
 * each material component comes from and what their 2D shading reads */
typedef struct box_transition_table_t {
    const ecs_table_t *table;       /**< The table, NULL before one is resolved */
    uint32_t owned;                 /**< 1 << component per material component or Border the
                                     *   table owns, which an entity reads from its own node */
    uint32_t absent;                /**< 1 << component per material component its entities
                                     *   have no value of, owned or inherited */
    uint32_t nodes[BOX_RENDER_TRANSITION_COMPONENTS]; /**< Node of the IsA base an inherited
                                     *   component comes from, or of the base that leaves an
                                     *   absent one, 0 for none */
    const Shape2D *shape;           /**< The Shape2D its drawn entities inherit, NULL for none */
    bool shape_owned;               /**< Its drawn entities own Shape2D */
    bool glyphs;                    /**< Its entities have the glyphs of a Text to shade */
    bool claims;                    /**< Its entities are mesh shapes that own a MaterialId, so
                                     *   the walk gives them a slot when they have none yet */
    bool reads;                     /**< Its entities own a material table slot (MaterialId)
                                     *   or have 2D shape or text shading; a mesh shape that
                                     *   inherits its material reads its base's slot, no patch */
} box_transition_table_t;

/** Main thread state of the transition extract */
struct box_render_transitions_t {
    ecs_query_t *query;             /**< Transition(self|up IsA), each transitioned
                                     *   component and TransitionNode, prefabs and disabled
                                     *   included; the extract visits its changed tables */
    const ecs_world_t *world;       /**< The world, read for the TransitionNode of an entity */
    int32_t node_count;             /**< Nodes that belong to an entity */
    ecs_vec_t dirty;                /**< ecs_entity_t of the entities that lost Transition
                                     *   since the last extract */
    ecs_vec_t gone;                 /**< uint32_t ids of the nodes whose entity lost
                                     *   TransitionNode, as a deleted entity does */
    ecs_vec_t created;              /**< uint32_t ids of the nodes made by the visits whose
                                     *   entity does not have their TransitionNode yet */
    ecs_vec_t active;               /**< uint32_t ids of nodes where a transition runs or a
                                     *   slot leaves, kept across extracts and updated by visits;
                                     *   the extract ends leaving slots and drops idle nodes */
    ecs_vec_t nodes;               /**< box_transition_node_t by node id, 0 unused */
    ecs_vec_t free;                 /**< uint32_t node ids to reuse */
    ecs_vec_t running;              /**< int32_t ids of the nodes a transition can run or leave
                                     *   in this frame, so the walks skip idle ones */
    int64_t stamp;                  /**< Extracts run */
    ecs_allocator_t allocator;      /**< Allocator of the maps the walks fill every frame, so
                                     *   their entries reuse memory instead of a malloc each */
    ecs_map_t moving;               /**< Entity to node id, nodes with an active transform
                                     *   transition in this frame */
    ecs_vec_t items;                /**< box_transition_item_t of this frame */
    ecs_vec_t stack;                /**< int32_t items of the walk still to visit */
    ecs_vec_t rels;                 /**< mat4 per item: the target chain from its node down to
                                     *   it, identity for a node */
    ecs_query_t *tagged;            /**< Entities with TransitionTransform */
    ecs_map_t kept;                 /**< Entity to 1, the drawn entities that keep
                                     *   TransitionTransform in this frame */
    ecs_vec_t tag_add;              /**< ecs_entity_t kept in this frame, in the order they
                                     *   were kept, which get the tag when they lack it */
    ecs_vec_t tag_remove;           /**< ecs_entity_t that lose the tag */
    ecs_vec_t ranges;               /**< box_draw_transition_range_t per item: the world
                                     *   matrices the node of the item can render with, while
                                     *   the draws record shadow regions */
    ecs_vec_t casting;              /**< bool per item: a shadow caster slot is at or below
                                     *   it, so it needs a range, while the draws record shadow
                                     *   regions */
    ecs_vec_t shadow_regions;       /**< box_render_shadow_region_t, the bounds of every pose
                                     *   the moving shadow casters can render at this frame */
    ecs_vec_t shadow_last;          /**< box_render_shadow_region_t, those of the last frame */
    box_render_draws_t *draws;      /**< State of the batches, stored when the slot system is
                                     *   registered, so no frame looks it up by name */
    ecs_vec_t material_slots;       /**< box_transition_material_t, the slots of the material
                                     *   table an active material transition patches in this
                                     *   frame, kept until the next so their target uploads */
    ecs_vec_t shadings;             /**< box_transition_material_t, the 2D shapes and texts an
                                     *   active material transition patches in this frame */
    ecs_query_t *tagged_material;   /**< Entities with TransitionMaterial */
    ecs_map_t kept_material;        /**< Entity to its shading plus 1, or to
                                     *   BOX_TRANSITION_UNSHADED for one without, the drawn
                                     *   entities that keep TransitionMaterial in this frame */
    ecs_map_t visited;              /**< Entity to 1, entities the walk of IsA instances saw */
    ecs_vec_t instances;            /**< ecs_entity_t, stack of the walk of IsA instances */
    ecs_vec_t instance_tables;      /**< ecs_table_t*, the tables of the IsA instances of the
                                     *   entity the walk of IsA instances expands */
    ecs_map_t fading;               /**< Entity to node id, nodes with an active Tint or Opacity
                                     *   transition in this frame */
    ecs_vec_t fade_items;           /**< box_transition_item_t of the walk of Tint and Opacity
                                     *   in this frame, a node before its descendants */
    ecs_vec_t fade_rels;            /**< box_transition_fade_rel_t per fade item: the chain from
                                     *   its node, excluded, down to it, included; identity for
                                     *   a node */
    ecs_map_t components;           /**< Component id to box_render_transition_component_t */
    ecs_query_t *tagged_opacity;    /**< Entities with TransitionOpacity */
    ecs_map_t kept_opacity;         /**< Entity to 1, the drawn entities that keep
                                     *   TransitionOpacity in this frame */
    ecs_vec_t box_shadows;          /**< box_transition_box_shadow_t, the drawn entities whose
                                     *   BoxShadow transitions in this frame */
    ecs_map_t box_shadow_index;     /**< Entity to its entry of box_shadows plus 1 */
    ecs_query_t *tagged_box_shadow; /**< Entities with TransitionBoxShadow */
    ecs_map_t kept_box_shadow;      /**< Entity to 1, the drawn entities that keep
                                     *   TransitionBoxShadow in this frame */
    int32_t leaving;                /**< Slots that are leaving in this frame, 0 skips the
                                     *   lookup of a leaving owner */
    ecs_vec_t lights;               /**< box_render_light_transition_t, the lights whose light
                                     *   or Rgb transitions in this frame */
    ecs_map_t light_index;          /**< Entity to its entry of lights plus 1 */
};

/** A record an active material transition patches: a slot of the material table or a drawn
 * 2D shape or text, and the node of each of its components that runs a transition */
typedef struct box_transition_material_t {
    ecs_entity_t entity;            /**< Owner of the slot, or the drawn entity */
    uint32_t slot;                  /**< Slot of the material table */
    bool shadow;                    /**< An AlphaCutoff or TextureTransform of the slot runs */
    int32_t fade;                   /**< Item of the drawn entity in the walk of Tint and
                                     *   Opacity, -1 for none */
    uint32_t nodes[BOX_RENDER_TRANSITION_COMPONENTS]; /**< Node of a component that runs a
                                     *   transition, 0 for the target */
} box_transition_material_t;

/** Get the component id of a transitionable component.
 *
 * @param component The component
 * @return The id
 */
ecs_entity_t box_transitions_id(
    box_render_transition_component_t component);

/** Check whether an entry opts in to animating adding or removing its component, and the
 * component has a neutral value for it.
 *
 * @param component The component
 * @param spec The valid entry, NULL for none
 * @param remove Whether to check on_remove, else on_add
 * @return Whether the change animates
 */
bool box_transitions_opts(
    box_render_transition_component_t component,
    const TransitionSpec *spec,
    bool remove);

/** Whether the instances of a table take part in a walk of IsA instances. It is called for
 * the table of the entity the walk starts at and before the entities of each table of
 * instances, so it may resolve what the entities of the table read into the context.
 *
 * @param world The world
 * @param s The state of the extract
 * @param table A table of IsA instances
 * @param ctx The context of the walk
 * @return Whether the walk visits its entities
 */
typedef bool (*box_transitions_table_filter_t)(
    const ecs_world_t *world,
    const box_render_transitions_t *s,
    const ecs_table_t *table,
    void *ctx);

/** What a walk of IsA instances does with each entity it visits.
 *
 * @param world The world
 * @param s The state of the extract
 * @param e The entity
 * @param row Row of the entity in the table the filter saw last, -1 for the entity the walk
 *            starts at
 * @param ctx The context of the walk
 */
typedef void (*box_transitions_instance_action_t)(
    ecs_world_t *world,
    box_render_transitions_t *s,
    ecs_entity_t e,
    int32_t row,
    void *ctx);

/** Visit an entity and its IsA instances, down every level. The entity is visited whatever the
 * filter returns; the instances of a table the filter rejects are not visited, but the walk
 * passes through the ones that are IsA bases themselves to reach their instances.
 *
 * The tables of the instances of an entity are listed before they are visited, so an action may
 * move an entity to another table.
 *
 * @param world The world
 * @param s The state of the extract, whose instances and instance_tables vectors hold the walk
 * @param e The entity
 * @param visited Entities to skip, which receives the visited ones, NULL to visit an entity that
 *                two bases reach twice
 * @param filter The tables whose instances are visited, NULL for every table
 * @param action What to do with each visited entity
 * @param ctx The context of the filter and the action
 */
void box_transitions_each_instance(
    ecs_world_t *world,
    box_render_transitions_t *s,
    ecs_entity_t e,
    ecs_map_t *visited,
    box_transitions_table_filter_t filter,
    box_transitions_instance_action_t action,
    void *ctx);

/** Check whether the slot of a component of a node runs or leaves at a time.
 *
 * @param node The node
 * @param component The component
 * @param time World time, the time of the packet
 * @return Whether the resolver renders a value other than the target, or the node leaves it
 */
bool box_transitions_slot_runs(
    const box_transition_node_t *node,
    box_render_transition_component_t component,
    double time);

/** Get the packet data offset of the transform of a slot of a dynamic_transform batch that
 * uploaded its run into this packet.
 *
 * @param d The state of the batches
 * @param p The packet
 * @param batch Index of the batch
 * @param slot The slot
 * @param out Receives the offset
 * @return The batch when it uploaded the transform of the slot, else NULL
 */
box_draw_batch_t* box_transitions_transform_data(
    box_render_draws_t *d,
    const box_render_packet_t *p,
    int32_t batch,
    int32_t slot,
    uint32_t *out);

/** Get the slot of a component of a node.
 *
 * @param node The node
 * @param component The component
 * @return The slot, NULL when the node stores none for the component
 */
box_transition_slot_t* box_transitions_slot(
    const box_transition_node_t *node,
    box_render_transition_component_t component);

/** Store the slots of exactly the components of a mask in a node, keeping the slots it has of
 * them and adding zeroed ones for the others.
 *
 * @param node The node
 * @param mask 1 << component per slot to store
 */
void box_transitions_slots_fit(
    box_transition_node_t *node,
    uint32_t mask);

/** Update the live slots of a node and the end of its transitions after a compare of a slot.
 *
 * @param node The node
 * @param component The component of the slot
 */
void box_transitions_track(
    box_transition_node_t *node,
    box_render_transition_component_t component);

/** Get the valid transitions of the components a Transition map lists, and whether they make
 * the entity a node: a component its table owns or one that animates in or out.
 *
 * @param world The world
 * @param s The state of the extract
 * @param map The Transition map of the entity
 * @param columns The columns of the transitionable components in its table, NULL for none
 * @param specs Receives the transition of each component, NULL for none
 * @param mask Receives 1 << component per component with a transition
 * @return Whether a listed component makes the entity a node
 */
bool box_transitions_specs(
    const ecs_world_t *world,
    const box_render_transitions_t *s,
    const Transition *map,
    void *const *columns,
    const TransitionSpec **specs,
    uint32_t *mask);

/** Compare a transitioned component of an entity to the last target sent, send what changed:
 * the first value sets without a transition, a changed value starts one with the spec of the
 * entry, and a value whose entry or component is gone snaps to its target.
 *
 * With on_add a value of a node that had none, owned or inherited, in the last frame sets the
 * neutral value and starts from it in the same packet. With on_remove a removed value without an
 * inherited one starts to the neutral value and the slot leaves until it no longer runs.
 *
 * Transform components, BoxShadow and lights keep the range of their targets since last idle,
 * widened by what the curve overshoots; an unchanged light takes the members that switch at once.
 * A material lobe that stops leaving marks its shapes changed (box_transitions_lobes_left).
 *
 * @param world The world
 * @param s The state of the extract
 * @param p The packet
 * @param e The entity of the node
 * @param node The node id
 * @param component The component
 * @param slot The slot of the component
 * @param spec The valid entry of the component, NULL when there is none
 * @param value The value the entity owns, NULL when it owns none
 */
void box_transitions_compare(
    ecs_world_t *world,
    box_render_transitions_t *s,
    box_render_packet_t *p,
    ecs_entity_t e,
    uint32_t node,
    box_render_transition_component_t component,
    box_transition_slot_t *slot,
    const TransitionSpec *spec,
    const void *value);

/** Mark the shapes that read the material lobes of a node as changed when one leaves: a lobe with
 * on_remove keeps them on the mesh shader with it (box_render_transitions_leaving), so their key
 * changes when the node is destroyed. Marks the entity of the node and its IsA instances.
 *
 * @param world The world
 * @param s The state of the extract
 * @param node The node
 */
void box_transitions_lobes_left(
    ecs_world_t *world,
    box_render_transitions_t *s,
    const box_transition_node_t *node);

/** Check whether a transition of a node can run or leave at a time: before the end of the
 * transitions its slots started, or with a light slot that runs or leaves.
 *
 * @param node The node
 * @param time World time, the time of the packet
 * @return Whether the walks of the frame visit it (running)
 */
bool box_transitions_runs(
    const box_transition_node_t *node,
    double time);

/** Register TransitionNode in the current scope: not inherited, and a copy has no node.
 *
 * @param world The world
 */
void box_transitions_node_define(
    ecs_world_t *world);

/** Create the query whose changed tables hold the entities whose Transition, transitioned
 * components or Disabled changed, owned or inherited over IsA, and the observers of the
 * entities that lose Transition and of the nodes of deleted entities.
 *
 * @param world The world
 * @param s The state of the extract
 */
void box_transitions_tracking(
    ecs_world_t *world,
    box_render_transitions_t *s);

/** Visit the entities that changed since the last extract: compare their components to the
 * last targets and make and free nodes. Then advance the active nodes no change visited, drop
 * the ones that went idle and fill the running list.
 *
 * @param world The world
 * @param s The state of the extract
 * @return The packet, NULL when no entity has a node or changed
 */
box_render_packet_t* box_transitions_changes(
    ecs_world_t *world,
    box_render_transitions_t *s);

/** End the leaving slots of a node that no change visits in this extract once their
 * transition no longer runs, and count the slots that still leave.
 *
 * @param world The world
 * @param s The state of the extract
 * @param node The node
 * @param time World time, the time of the packet
 */
void box_transitions_advance(
    ecs_world_t *world,
    box_render_transitions_t *s,
    box_transition_node_t *node,
    double time);

/** Get a node of the running list.
 *
 * @param s The state of the extract
 * @param index Index in the running list
 * @param id Receives the node id
 * @return The node
 */
const box_transition_node_t* box_transitions_running(
    const box_render_transitions_t *s,
    int32_t index,
    int32_t *id);

/** Get the private state of a node.
 *
 * @param s The state of the extract
 * @param node The node id
 * @return The node, NULL when the id is not in use
 */
box_transition_node_t* box_transitions_node_state(
    const box_render_transitions_t *s,
    uint32_t node);

/** Keep a private tag on an entity in this frame, queueing it for box_transitions_retag the
 * first time.
 *
 * @param s The state of the extract
 * @param kept The entities that keep the tag in this frame
 * @param e The entity
 * @return The value of the entity in kept, 1 when it was not kept before
 */
ecs_map_val_t* box_transitions_keep(
    box_render_transitions_t *s,
    ecs_map_t *kept,
    ecs_entity_t e);

/** Take a private tag from the entities this frame did not keep it on and give it to the kept
 * ones that lack it, which rekeys their slots, then empty the kept entities for the next frame.
 *
 * @param world The world
 * @param s The state of the extract
 * @param kept The entities that keep the tag in this frame
 * @param tagged The query of the entities with the tag
 * @param tag The tag
 */
void box_transitions_retag(
    ecs_world_t *world,
    box_render_transitions_t *s,
    ecs_map_t *kept,
    ecs_query_t *tagged,
    ecs_entity_t tag);

/** Get the packet data offset of the shading of a slot of a batch that uploaded its run into
 * this packet: a box_render_shading_t of a 2D batch, a box_render_mesh_shading_t of a mesh
 * batch.
 *
 * @param d The state of the batches
 * @param p The packet
 * @param batch Index of the batch
 * @param slot The slot
 * @param out Receives the offset
 * @return Whether the batch uploaded the shading of the slot
 */
bool box_transitions_shading_data(
    box_render_draws_t *d,
    const box_render_packet_t *p,
    int32_t batch,
    int32_t slot,
    uint32_t *out);

/** Point the target material of a shading record of an entity at the fade node it is under,
 * with the chain from the node down to it, when an active Tint or Opacity transition reaches
 * it. The node of the entity itself renders its own Tint and Opacity.
 *
 * @param s The state of the extract
 * @param fade The item of the entity in the walk of Tint and Opacity, -1 for none
 * @param time World time, the time of the packet
 * @param target The target material
 */
void box_transitions_fade_target(
    const box_render_transitions_t *s,
    int32_t fade,
    double time,
    box_draw_transition_material_t *target);

/** Give the components of a target material whose node leaves them (box_transition_slot_t
 * leaving) the neutral value the node animates to, and set their present bit, as the entity no
 * longer has them and the resolver only patches a component the target has.
 *
 * @param s The state of the extract
 * @param target The target material, with its nodes
 */
void box_transitions_leaving_target(
    const box_render_transitions_t *s,
    box_draw_transition_material_t *target);

/** Find the drawn entities whose BoxShadow has an active transition in this frame, before the
 * batches are sent, and keep TransitionBoxShadow on them, which keys their shadow slot dynamic.
 *
 * @param world The world
 * @param s The state of the extract
 * @param p The packet, NULL when no entity has Transition
 */
void box_transitions_box_shadows(
    ecs_world_t *world,
    box_render_transitions_t *s,
    const box_render_packet_t *p);

/** Get the entry of an entity whose BoxShadow transitions in this frame.
 *
 * @param s The state of the extract
 * @param e The entity
 * @return The entry, NULL for none
 */
box_transition_box_shadow_t* box_transitions_box_shadow_of(
    const box_render_transitions_t *s,
    ecs_entity_t e);

/** Send the box shadow record of every drawn entity whose BoxShadow transitions in this frame,
 * after the poses, which the records read.
 *
 * The slot is looked up again, so a shadow that lost its slot since the walk, as a removed
 * BoxShadow frees it, sends nothing.
 *
 * @param world The world
 * @param s The state of the extract
 * @param d The state of the batches
 * @param p The packet
 */
void box_transitions_send_box_shadows(
    const ecs_world_t *world,
    const box_render_transitions_t *s,
    box_render_draws_t *d,
    box_render_packet_t *p);

/** Find the lights whose PointLight or SpotLight runs or leaves, or whose Rgb runs, in this
 * frame: the entities of the nodes and their IsA instances, prefabs excluded. A frame without
 * such a node visits no entity.
 *
 * @param world The world
 * @param s The state of the extract
 * @param p The packet, NULL when no entity has Transition
 */
void box_transitions_lights(
    ecs_world_t *world,
    box_render_transitions_t *s,
    const box_render_packet_t *p);

/** Check whether a node leaves a component (box_transition_slot_t leaving).
 *
 * @param s The state of the extract
 * @param node The node id
 * @param component The component
 * @return Whether the slot of the component leaves
 */
bool box_transitions_slot_leaving(
    const box_render_transitions_t *s,
    uint32_t node,
    box_render_transition_component_t component);

/** Resolve what the entities of a table read for the material walks.
 *
 * A material component they inherit comes from the node of the base that has it. One they have
 * no value of comes, while slots leave, from the nearest IsA base that left it. Prefabs have no
 * 2D shading.
 *
 * @param world The world
 * @param s The state of the extract
 * @param table The table
 * @param t Receives the resolved table
 */
void box_transitions_table_resolve(
    const ecs_world_t *world,
    const box_render_transitions_t *s,
    const ecs_table_t *table,
    box_transition_table_t *t);

/** Get the components the 2D shading of an entity reads, 0 for an entity without 2D shading:
 * its 2D shape, without Border for a Line, and the glyphs of its Text.
 *
 * @param t The resolved table of the entity
 * @param shape The Shape2D of the entity, NULL for none
 * @return 1 << box_render_transition_component_t per component
 */
uint32_t box_transitions_table_shading(
    const box_transition_table_t *t,
    const Shape2D *shape);

/** Get the Shape2D of an entity that the 2D shading of its resolved table reads.
 *
 * @param world The world
 * @param t The resolved table of the entity
 * @param e The entity
 * @return The shape, NULL for none
 */
const Shape2D* box_transitions_table_shape(
    const ecs_world_t *world,
    const box_transition_table_t *t,
    ecs_entity_t e);

/** Find the nodes whose running transitions a record of an entity reads: for each component of
 * a mask, the node the value comes from (box_transitions_owner) when its transition runs.
 *
 * @param s The state of the extract
 * @param t The resolved table of the entity
 * @param own The node of the entity, 0 for none
 * @param mask 1 << box_render_transition_component_t per component the record reads
 * @param time World time, the time of the packet
 * @param out Receives the nodes, 0 for a component at its target
 * @return 1 << component per component with a node, 0 for none
 */
uint32_t box_transitions_table_nodes(
    const box_render_transitions_t *s,
    const box_transition_table_t *t,
    uint32_t own,
    uint32_t mask,
    double time,
    uint32_t *out);

/** Get the node of an entity from the TransitionNode column of its table.
 *
 * @param s The state of the extract
 * @param ids The TransitionNode column, NULL when the table has none
 * @param row The row of the entity
 * @param e The entity
 * @return The node id, 0 for none
 */
uint32_t box_transitions_table_own(
    const box_render_transitions_t *s,
    const TransitionNode *ids,
    int32_t row,
    ecs_entity_t e);

/** Find the node of the value of a component an entity renders: the node of the entity or the
 * IsA base that owns the value, or while no entity owns one, the node that leaves it.
 *
 * @param world The world
 * @param s The state of the extract
 * @param e The entity
 * @param component The component
 * @return The node, 0 for none
 */
uint32_t box_transitions_owner(
    const ecs_world_t *world,
    const box_render_transitions_t *s,
    ecs_entity_t e,
    box_render_transition_component_t component);

/** Get the index of the value of a component among the values of a mask of components, the
 * count of the components of the mask before it.
 *
 * @param mask 1 << component per component that has a value
 * @param component The component
 * @return The index of its value
 */
int32_t box_render_transition_index(
    uint32_t mask,
    box_render_transition_component_t component);

/** Get the description of a transitionable component: its id, flags and field layout.
 *
 * @param component The component
 * @return The description
 */
const box_render_transition_layout_t* box_render_transition_layout(
    box_render_transition_component_t component);

/** Copy the fields of a component value into a value of a record or the table, zeroing the
 * padding, so values compare and copy as bytes. A light also keeps the members that switch at
 * once (bake, shadows and shadow_resolution), which are neither compared nor mixed.
 *
 * @param component The component
 * @param src The component value
 * @param dst Receives BOX_RENDER_TRANSITION_VALUE bytes
 */
void box_render_transition_pack(
    box_render_transition_component_t component,
    const void *src,
    void *dst);

/** Check whether two values of a component have the same bytes in every field.
 *
 * @param component The component
 * @param a A value
 * @param b A value
 * @return Whether no field differs
 */
bool box_render_transition_equal(
    box_render_transition_component_t component,
    const void *a,
    const void *b);

/** Interpolate two values of a component per field: floats linearly, uint8_t fields in float,
 * rounded and clamped to 0..255. 0 and 1 give the exact end values; a t outside 0..1, from a
 * CubicBezier whose y overshoots, extrapolates past them.
 *
 * @param component The component
 * @param from The value at 0
 * @param to The value at 1
 * @param t Eased progress
 * @param out Receives the value, BOX_RENDER_TRANSITION_VALUE bytes
 */
void box_render_transition_mix(
    box_render_transition_component_t component,
    const void *from,
    const void *to,
    float t,
    void *out);

/** Get the neutral value of a component for a target: the value that renders like not having
 * the component, with the fields that have no neutral of their own taken from the target.
 *
 * An added component animates from it (on_add) and a removed one to it (on_remove), so a Tint
 * fades in its own color.
 *
 * Pure, with no world access. A component without a neutral value (Position, Rgb, AlphaCutoff,
 * Transmission) gives the target.
 *
 * @param component The component
 * @param target The target, packed (box_render_transition_pack)
 * @param out Receives the neutral value, packed, BOX_RENDER_TRANSITION_VALUE bytes; may be target
 * @return Whether the component has a neutral value
 */
bool box_render_transition_neutral(
    box_render_transition_component_t component,
    const void *target,
    void *out);

/** Check whether adding or removing a component can animate from or to its neutral value.
 *
 * @param component The component
 * @param remove Whether the component is removed, else added
 * @return Whether it has a neutral value for the change
 */
bool box_render_transition_animates(
    box_render_transition_component_t component,
    bool remove);

/** Get the components whose description has one of a set of flags.
 *
 * @param flags BOX_RENDER_TRANSITION_RANGED, _TABLE or _LOBE flags
 * @return 1 << box_render_transition_component_t per component
 */
uint32_t box_render_transition_mask(
    uint32_t flags);

/** Check whether the description of a component has one of a set of flags.
 *
 * @param component The component
 * @param flags BOX_RENDER_TRANSITION_RANGED, _TABLE or _LOBE flags
 * @return Whether it has one of them
 */
bool box_render_transition_has(
    box_render_transition_component_t component,
    uint32_t flags);

/** Widen the per field range of the targets of a transform component, a BoxShadow or a light
 * by what a CubicBezier can overshoot: from + (to - from) * e, e in the hull of 0, y1, y2 and 1,
 * is at most max(y1, y2) - 1 or -min(y1, y2) widths beyond it. Presets do not overshoot.
 *
 * @param component The component, nothing for one without BOX_RENDER_TRANSITION_RANGED
 * @param spec The transition of the start
 * @param lo The per field minimum, widened: three floats, four (offset_x, offset_y, blur and
 * spread) for a BoxShadow, two (intensity and range) for a PointLight and four (intensity,
 * range, inner and outer angle) for a SpotLight
 * @param hi The per field maximum, widened
 */
void box_render_transition_widen(
    box_render_transition_component_t component,
    const TransitionSpec *spec,
    float *lo,
    float *hi);

/** Linear progress of a transition at a time: 0 until the delay passed, then up to 1 over the
 * duration. A duration of 0 jumps from 0 to 1 at the end of the delay.
 *
 * @param start World time of the start
 * @param delay Seconds of delay
 * @param duration Seconds of the transition
 * @param time World time
 * @return The progress, 0 to 1
 */
float box_render_transition_progress(
    double start,
    float delay,
    float duration,
    double time);

/** Check whether a transition runs at a time, its progress under 1. The game thread and the
 * resolver both decide with this function, so they agree on the last active packet.
 *
 * @param start World time of the start
 * @param delay Seconds of delay
 * @param duration Seconds of the transition
 * @param time World time, the time of a packet
 * @return Whether the rendered value is not yet the target
 */
bool box_render_transition_running(
    double start,
    float delay,
    float duration,
    double time);

/** Create an empty transition table.
 *
 * @param t The table
 */
void box_render_transition_table_init(
    box_render_transition_table_t *t);

/** Free a transition table.
 *
 * @param t The table
 */
void box_render_transition_table_fini(
    box_render_transition_table_t *t);

/** Apply the transition records of a packet, evaluate every running transition at its time
 * and patch the transforms of its pose and slot records, parent nodes first, on the thread
 * that consumes the packets, before the backend renders it.
 *
 * Returns at once when the packet has no records and no transition runs. Allocates only when
 * a record creates a node past the end of the table.
 *
 * @param t The table
 * @param p The packet
 */
void box_render_transition_resolve(
    box_render_transition_table_t *t,
    box_render_packet_t *p);

/** Get the value of a component of a node at the time of the last resolved packet.
 *
 * @param t The table
 * @param node The node id
 * @param component The component
 * @param out Receives the value, the size of the component
 * @return Whether the node exists and has a value of the component
 */
bool box_render_transition_table_value(
    const box_render_transition_table_t *t,
    uint32_t node,
    box_render_transition_component_t component,
    void *out);

/** Get the number of nodes with a running transition.
 *
 * @param t The table
 * @return The nodes
 */
int32_t box_render_transition_table_active(
    const box_render_transition_table_t *t);

/** Get the transition resolver table of the packet ring of a world. It belongs to the render
 * thread: read it on the main thread only after box_render_sync, while no packet is being
 * rendered.
 *
 * @param world The world
 * @return The table
 */
box_render_transition_table_t* box_render_transition_table_get(
    ecs_world_t *world);

/** Register the system that detects the changes of transitioned components and sends the
 * transition records, a system of RenderExtract.
 *
 * @param world The world
 */
void box_render_transitions_init(
    ecs_world_t *world);

/** Register the system that sends the pose and slot records of the active transform
 * transitions, a system of RenderExtract that runs after the batches were sent and before the
 * shadow tiles take the regions of the casters.
 *
 * @param world The world
 */
void box_render_transitions_slots_init(
    ecs_world_t *world);

/** Get the state of the transition extract of a world, from the RenderTransitionState
 * singleton.
 *
 * @param world The world
 * @return The state, NULL without the extract
 */
box_render_transitions_t* box_render_transitions_get(
    const ecs_world_t *world);

/** Get the transitionable component of a component id.
 *
 * @param s The state of the transition extract
 * @param component The component id
 * @param out Receives the transitionable component
 * @return Whether the id is transitionable
 */
bool box_render_transition_component(
    const box_render_transitions_t *s,
    ecs_entity_t component,
    box_render_transition_component_t *out);

/** Get the node id of an entity.
 *
 * @param s The state of the transition extract
 * @param entity The entity
 * @return The node id, 0 when the entity has no node
 */
uint32_t box_render_transitions_node(
    const box_render_transitions_t *s,
    ecs_entity_t entity);

/** Check whether an entity renders a component it no longer has, owned or inherited, on its
 * way to the neutral value of an on_remove (box_transition_slot_t leaving), as the last extract
 * saw it.
 *
 * @param world The world
 * @param s The state of the transition extract, NULL for none
 * @param entity The entity
 * @param component The component
 * @return Whether the component of the entity leaves
 */
bool box_render_transitions_leaving(
    const ecs_world_t *world,
    const box_render_transitions_t *s,
    ecs_entity_t entity,
    box_render_transition_component_t component);

/** Check whether the transition of a component of a node runs at a time, as the resolver
 * decides it: from the same start time, delay and duration, with box_render_transition_running.
 *
 * @param s The state of the transition extract
 * @param node The node id
 * @param component The component
 * @param time World time, the time of the packet
 * @return Whether the resolver renders a value other than the target at that time
 */
bool box_render_transitions_active(
    const box_render_transitions_t *s,
    uint32_t node,
    box_render_transition_component_t component,
    double time);

#endif
