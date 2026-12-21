# Portal

`box.portal` (`BoxPortal`, `include/box/portal.h`) holds the openings between spaces
(`VisPortal`), occluders and sensors. A view with `CullSettings.portals` draws only what its
camera sees through open portals. The components and their fields are documented in the header;
this page covers streaming and warps.

The spaces themselves are `box.space` (`BoxSpace`, `include/box/space.h`, `src/space`): `VisSpace`,
what owns an entity (`InSpace`, `SpaceOwner`), `PortalActor`, `SpaceStatus` / `SpaceState` /
`SpaceRequest`, and the space index (slots, owner codes, the point lookup and the movers that
carry spaces), with functions named `box_space_*`. It does not know about portals; portal builds
its index on top of it. Scripts that use these components need `using box.space` as well as
`using box.portal`.

A feature that has to keep spaces apart (the space of an entity, the isolation test, enter
and leave events) uses the space API: [space.md](space.md).

## Streaming

A space with a `SpaceSource` streams its content: the children of a prefab (or of a `.flecs` file), instantiated under a
child named `content` of the space. Everything else under the space (its portals, its floor and
walls, scripts on it) is its shell and stays while it is unloaded, so the index, the traversal and
doors still know the space.

```
prefab VaultContent { desk : Desk { Position: {20, 0, 5} } }
vault {
  VisSpace: {shape: [{15, 0}, {25, 0}, {25, 10}, {15, 10}], height: 3}
  SpaceSource: {prefab: VaultContent, budget: 32, unload_after: 20}
}
```

| `SpaceSource` field | Use |
| --- | --- |
| `prefab` | Prefab whose children are the content; none or not alive makes the space `Failed` |
| `file` | Or, when `prefab` is 0, a `.flecs` file ([streaming](streaming.md#a-file-as-the-source)) |
| `budget` | Entities created per frame, 0 for 64 |
| `unload_after` | Seconds unseen and without actors before it unloads, 0 for 10, negative for never |
| `request` | `Auto` (default), `Load` (load and keep loaded), `Unload` (unload and keep unloaded) |

Give a streamed space its `shape` and `height`: derived from its floors and walls they vanish when
those are content, and with them the space's owner code.

### Status

`SpaceStatus {state, progress}` is on every `VisSpace` and `VisPortal`, read only (RuntimeState).
States: `Unloaded`, `Loading`, `Loaded`, `Unloading`, `Failed`. A space without a source is
`Loaded`. On a portal it is the status of its least loaded side. It changes with an OnSet, so a
script that reads `this[SpaceStatus]` runs again then (templates react to `this[...]` only, which
is why portals carry it).

`progress` rises from 0 while loading: entities created plus jobs of the content finished, over
the prefab's entities plus the most jobs seen in flight (`box_jobs_under`). It stays below 1 until
`Loaded`.

### Loading and unloading

Spaces are a user of [box.streaming](streaming.md): `SpaceSource` is copied into the space's
`StreamingSource` and its `StreamingStatus` into `SpaceStatus`. Each frame box.portal wants the
spaces a view, a sensor or an actor needs, and gives every portal the status of its least
loaded side once they moved on:

- **Load** when a view's traversal saw the space or a portal into it facing the eye within the
  frustum, open or shut (`box_portal_index_seen`, from `box_render_portals`), when a
  `PortalSensor` of one of its portals is near, when a `PortalActor` stands in it (past a shut
  bare opening), or on `request: Load`.
- **Loading**: top-level children of the prefab are instantiated (IsA, named after the child)
  within the budget, a whole child at a time; then two frames pass for the loads they started,
  and the space is `Loaded` once no job for an entity of the content is in flight. Assets load on
  `box.jobs` as anywhere else; entity creation is main thread only.
- **Unload** after `unload_after` seconds without being seen and without a `PortalActor` in the
  space (its `InSpace`, or its position), or on `request: Unload`: `Unloading` for a frame, then
  the content is deleted (its GPU data goes with its entities) and the space is `Unloaded`.
  Owner codes are slots, so no other space's code changes, nor its own on reload.

Why a prefab and not a `.flecs` file: a scene is evaluated as one script in one call, and an
evaluation cannot be resumed, so a file could not honor a per-frame entity budget.

### Portals into a space that is not Loaded

The index counts such a portal shut whatever `VisPortal.open` says: the traversal does not look
through it, picking rays and light do not cross it, and an actor crossing its plane does not
follow it. A door shows its shut panel. A bare opening has no fill: nothing is drawn behind it
until the space loads (in the demo, the view's clear color shows through).

The shell keeps its collision (its floor, walls and the generated room geometry). Only a door
panel stops an actor physically, but an actor never enters a space that is not Loaded: one that
walks through a shut bare opening keeps its space, makes the space it stands in load, and enters
it once it is Loaded.
Put a `PortalDoor` in streamed openings. Bodies that are not actors left in a space that unloads
rest on the shell, not on the content.

### Doors

`PortalDoor` (`etc/scenes/portal/door.flecs`) does not open while `this[SpaceStatus]` is not
`Loaded`, as if locked. It does not write `VisPortal.locked`, which stays the lock that scripts
such as the doors screen set. `status_lamp: true` adds a lamp over the door: red unloaded or
failed, amber loading or unloading, green loaded. `test/assets/portal/stream.flecs` shows one.

## Warps

A warp is two portals linked as one doorway, anywhere in the world: `VisPortal.link` names the
other end on one of them, and the other end links back (a conflicting link, a link to itself or
into another scene is warned about and ignored). In a script, put the link on the end declared
second: a name declared later does not resolve yet.

```
ga { Position: {0, 1.2, 2}; VisPortal: {size: {2, 2.4}, normal: {0, 0, -1}, front: hall} }
gb { Position: {200, 1.2, 5}; VisPortal: {size: {2, 2.4}, normal: {0, 0, 1}, front: far, link: ga} }
```

### Sides

A warp is entered from the front of an end, moving along its normal, and leads out of the front
of the other end, moving against that end's normal. The back of an end means nothing: the index
sets it to the front of the other end, so a warp into a space that is not `Loaded` counts shut
like any portal into one, and no space lists a warp among its links (the traversal, light and
bakes do not look through it). `test/assets/portal/warp.flecs` is a demo.

### Dormant ends and dialing

A portal with the same space on both sides is no opening: the index skips it, and warns unless
its `back` is set. An end that names its own front as its back is a dormant warp end, skipped
without a warning, and it becomes a warp once a portal links to it. Several dormant ends and
one gate that names one of them in `link` make a dial: setting the gate's `VisPortal.link` at run
time rebuilds the index, the end it named before goes dormant again and its feed is deleted.
Give the gate the same `back` as its front, so it is dormant too while its `link` is 0.

```
bay_a { VisPortal: {size: {1.1, 2.1}, normal: {0, 0, -1}, front: bay_a_space, back: bay_a_space} }
bay_b { VisPortal: {size: {1.1, 2.1}, normal: {0, 0, -1}, front: bay_b_space, back: bay_b_space} }
gate {
  VisPortal: {size: {1.1, 2.1}, normal: {0, 0, 1}, front: hall, back: hall, link: bay_a}
  PortalDoor: {auto_open: true, status_lamp: true}
}
```

A `PortalDoor` on the gate stays shut until the dialed space is `Loaded`, and its lamp shows that
space's state. A `PortalSensor` on a warp end also notices actors within its radius of the
other end, so the door stays open for a walker that went through and comes back.
`etc/scenes/portal/gate_screen.flecs` is a dial screen; portal_bunker's corridor gate leads into
coincident bays of the freighter's container (`portal_bunker/freighter/container`), into the
cargo ship's wheelhouse (`portal_bunker/cargo_ship/deckhouse`), a room that is not streamed, and
into a town, a world apart (below).

Coincident destinations can share one door out of them: a plain portal whose `back` is the room
outside and whose `front` follows the dial. The dial screen takes a door per destination
(`doors`, 0 for none) and sets that portal's `VisPortal.front` to the dialed space, which rebuilds
the index like a new `link`. The bays leave by one `PortalDoor` into the freighter's hold, so there
is one panel, not one per bay; the wheelhouse has none, and dialing it leaves the door as it was.

### A world apart

A destination may be a world of its own where another already stands: a space with
`VisSpace.apart`. The point lookup (`box_space_at`, and the space found where an actor, a view, a
light or a picking ray stands) never finds it, so nothing walks, falls or flies into it, and an
actor in it stays in it wherever it goes, past its outline too: it is entered and left only through
its portals and warps, and for streaming an actor in it occupies only it.

The sky shows over it as over the outdoors and the scene's ambient lights it; its `sun` is
unshadowed, and what it owns casts no sun shadow in any view, so it never shades the place it
shares. Particles, like shapes, draw only in the views that see the space of their emitter, and
the water and ladders a walker finds are, like what it collides with, those its space admits.

```
town_world {
  VisSpace: {shape: [{-60, -60}, {60, -60}, {60, 60}, {-60, 60}], height: 60, sun: 1, apart: true}
  SpaceSource: {file: "etc/scenes/portal_bunker/worlds/town_content.flecs", unload_after: 10}
  meadow { Position: {0, 0.74, 0}; Box: {120, 0.4, 120} }
  warp {
    Position: {0, 2.09, 24}
    VisPortal: {size: {2.2, 2.2}, normal: {0, 0, 1}, front: town_world, back: town_world}
  }
}
```

portal_bunker's gate dials one where the bunker stands, `portal_bunker/worlds/town`: the town
scene's streets (`assets.Town`) streamed from a file onto a meadow. Give such a world a floor out to
its outline: an actor that walks off it falls, but stays in it.

### Crossing

The transform of the pair, `T = end_b * flip * end_a^-1` (the flip turns half way about the up
axis of the opening), is kept per end in f64 and made again after the movers are placed. A
`PortalActor` whose path in a frame passes the front of an open end inside its rectangle goes
through it: its `Position`, the yaw of its `Rotation`, its `Velocity` and the velocity of its
first person or camera controller go through `T`, and its `InSpace` becomes the space the warp
leads to, in the same frame and without bouncing back.

In a space a mover carries (a ship under way) the path of an actor, for warps and for the doors
it follows its space through, is taken on the mover: its place on the mover a frame ago and now,
both put where the index has the mover. In world space the ship's travel between frames put the
start of the path past a bay's warp end (the walker never warped) or beside a hatch (a frame in
the outdoors).

### Feed

Each end gets a feed once a window view exists (the first view that clears of a surface without a
texture): a child `warp_screen`, a quad on the opening facing out of its front, and a child
`warp_feed`, a `Surface` with a `texture`, a `view` and a `camera`. While the eye of the window view
is within two near distances of the opening, the quad stands that far behind it, so the near plane
does not clip it away as the eye crosses; further off it is flush with the opening. Every frame
(`WarpFeeds`, PreStore) the camera stands at `T` times the camera of the window view, in the space
the warp leads to, with its field of view. The camera carries `PortalFeedEye`: the traversal and the
light walk start in its space although its eye stands outside it. The feed is the size of the window
view, so the screen shows one texel per pixel, renders while its screen is seen and pauses while the
warp is shut. An end that is no longer linked loses both children. The screen shows the texture in
its emissive slot with `MappingScreen`: its texture coordinates are the position of the fragment on
the window, so it lines up with the window from any angle.

An end that has a `warp_screen` child of its own before its feed is made keeps it: the feed adds
its texture, but not the quad or its placing, so the scene gives the screen its shape and place.
A round warp is a square opening with a disc screen (an `NGon`) a little behind it, as the
portal_bunker gate and bays have. Crossing still tests the square, so the corners outside the disc
pass too: put a ring or frame there. When such an end goes dormant its screen stays, without the
feed's texture, in its own color, and it belongs to the end's front alone, like what stands in a
linked end. Tag the screen and a ring near the floor `box.spatial.Ignore`, or
the walker bumps into them. A screen under a mover (a ship) needs `DynamicTransform`: spread, it
was drawn black on some frames, and the auto exposure turned those into whole black frames.

### Seamless

The feed camera stands behind the far end, outside the space it looks into, so it clips at that
end: it carries `PortalFeedClip`, the plane of the far end keeping the space the warp leads to,
and the render makes the plane the oblique near plane of its view (`box_render_view_near_clip`,
the projection planar reflections use). Nothing between the camera and the far end shows, at any
angle; the cull of the view uses the same projection, so its depth pyramid and its frustum agree
with what it draws. When the eye stands on the far end's own side (the window camera behind the
near end), the plane is dropped and the feed keeps its plain near plane. It is dropped too while
the feed camera stands nearer the far end than its near distance, as the eye is about to cross:
an oblique plane inside the near plane leaves the feed empty, which showed as a black or sky frame
at every crossing, and the near plane already cuts what stands in between.

### Limits

- One recursion level: in any view that renders into a texture a `MappingScreen` quad shows a flat
  fill (its emissive color), so a warp seen through a warp, or in a CCTV feed, is a white pane.
- The warp is drawn through a texture the size of the window, not as its own pass inside the
  stencil marks of the view: a feed renders the far space once more per seen end, a view other
  than the window view (or a HiDPI window, whose points are fewer than its pixels) sees it
  resampled, and effects of the window view (bloom, temporal) do not run in the feed.
- The feed follows one viewer, the window view; other views see the same picture.
- The feed is stored as an 8 bit sRGB image without tone mapping, so light above 1 clips.
- Crossing turns only the yaw of `Rotation`: a tilted warp gives a walker no roll.
- `Position` and `Velocity` are taken as world values: right for scene roots, not for an entity
  whose parent turns.
- Thrown bodies cross only as `PortalActor`s with a `Velocity`.
- No light or sun passes a warp.
- An apart space has no sun shadows: its sun is unshadowed.
- A shut warp pauses its feed: the screen keeps the last picture, for a far space that unloaded
  the room as it was.
