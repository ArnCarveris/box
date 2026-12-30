# Portal

`box.portal` (`BoxPortal`, `include/box/portal.h`) holds the openings between sectors
(`Portal`), occluders and sensors. A view with `CullSettings.portals` draws only what its
camera sees through open portals. The components and their fields are documented in the header;
this page covers streaming and warps.

`Portal` and `Occluder` are tags over an `AreaRect {size, normal}` (`box.view`), as `Sector` is one
over an `AreaVolume`. A portal always has `PortalSides`, `PortalLink` and `PortalCover` too;
`PortalGlass`, `PortalPassThrough` and `PortalSkyOnly` are added to the portals that need them.

The sectors themselves are in `box.view` (`include/box/scene.h`, `src/view`): `Sector`, what owns an
entity (`InSector`, `SectorOwner`), `PortalActor`, and the sector index (slots, owner codes, the
point lookup and the movers that carry sectors), with functions named `box_sector_*`. It does not
know about portals; portal builds its index on top of it. Scripts that use these components need
`using box.view` as well as `using box.portal`, and `using box.streaming` for `StreamingSource`.

A feature that has to keep sectors apart (the sector of an entity, the isolation test, enter
and leave events) uses the sector API: [sectors.md](sectors.md).

## Streaming

A sector with a `StreamingSource` streams its content: the children of a prefab (or of a `.flecs`
file), instantiated under a child named `content` of the sector. Everything else under the sector
(its portals, its floor and walls, scripts on it) is its shell and stays while it is unloaded, so
the index, the traversal and doors still know the sector.

```
prefab VaultContent { desk : Desk { Position: {20, 0, 5} } }
vault {
  Sector
  AreaVolume: {shape: [{15, 0}, {25, 0}, {25, 10}, {15, 10}], height: 3}
  StreamingSource: {prefab: VaultContent, budget: 32, unload_after: 20}
}
```

The fields are in [streaming.md](streaming.md); a prefab that is not alive makes the sector
`Failed`. With the `Auto` request it loads and unloads as below.

Give the `AreaVolume` of a streamed sector its `shape` and `height`: derived from its floors and
walls they vanish when those are content, and with them the sector's owner code.

### Status

`StreamingStatus {state, progress}` is on every `Sector` and `Portal`, read only (RuntimeState).
States: `Unloaded`, `Loading`, `Loaded`, `Unloading`, `Failed`. A sector without a source is
`Loaded`. On a portal it is the status of its least loaded side. It changes with an OnSet, so a
script that reads `this[StreamingStatus]` runs again then (templates react to `this[...]` only, which
is why portals carry it).

`progress` rises from 0 while loading: entities created plus jobs of the content finished, over
the prefab's entities plus the most jobs seen in flight (`box_jobs_under`). It stays below 1 until
`Loaded`.

### Loading and unloading

Sectors are a user of [box.streaming](streaming.md). Each frame box.portal wants the sectors a
view, a sensor or an actor needs, and gives every portal the status of its least loaded side once
they moved on:

- **Load** when a view's traversal saw the sector or a portal into it facing the eye within the
  frustum, open or shut (`box_portal_index_seen`, from `box_render_portals`), when a
  `PortalSensor` of one of its portals is near, when a `PortalActor` stands in it (past a shut
  bare opening), or on `request: Load`.
- **Loading**: top-level children of the prefab are instantiated (IsA, named after the child)
  within the budget, a whole child at a time; then two frames pass for the loads they started,
  and the sector is `Loaded` once no job for an entity of the content is in flight. Assets load on
  `box.jobs` as anywhere else; entity creation is main thread only.
- **Unload** after `unload_after` seconds without being seen and without a `PortalActor` in the
  sector (its `InSector`, or its position), or on `request: Unload`: `Unloading` while
  the content is deleted, 8 ms a frame (its GPU data goes with its entities), then `Unloaded`.
  Owner codes are slots, so no other sector's code changes, nor its own on reload.

Why a prefab and not a `.flecs` file: a scene is evaluated as one script in one call, and an
evaluation cannot be resumed, so a file could not honor a per-frame entity budget.

### Portals into a sector that is not Loaded

The index counts such a portal shut whatever `PortalCover.open` says: the traversal does not look
through it, picking rays and light do not cross it, and an actor crossing its plane does not
follow it. A door shows its shut panel. A bare opening has no fill: nothing is drawn behind it
until the sector loads (in the demo, the view's clear color shows through).

The shell keeps its collision (its floor, walls and the generated room geometry). Only a door
panel stops an actor physically, but an actor never enters a sector that is not Loaded: one that
walks through a shut bare opening keeps its sector, makes the sector it stands in load, and enters
it once it is Loaded.
Put a `PortalDoor` in streamed openings. Bodies that are not actors left in a sector that unloads
rest on the shell, not on the content.

### Doors

`PortalDoor` (`etc/scenes/portal/door.flecs`) does not open while `this[StreamingStatus]` is not
`Loaded`, as if locked. It does not write its `locked`, which stays the lock that scripts
such as the doors screen set. `status_lamp: true` adds a lamp over the door: red unloaded or
failed, amber loading or unloading, green loaded. `test/assets/portal/stream.flecs` shows one.

## Warps

A warp is two portals linked as one doorway, anywhere in the world: `PortalLink` names the
other end on one of them, and the other end links back (a conflicting link, a link to itself or
into another scene is warned about and ignored). In a script, put the link on the end declared
second: a name declared later does not resolve yet.

```
ga {
  Position: {0, 1.2, 2}
  Portal
  AreaRect: {size: {2, 2.4}, normal: {0, 0, -1}}
  PortalSides: {front: hall}
}
gb {
  Position: {200, 1.2, 5}
  Portal
  AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}
  PortalSides: {front: far}
  PortalLink: {portal: ga}
}
```

### Sides

A warp is entered from the front of an end, moving along its normal, and leads out of the front
of the other end, moving against that end's normal. The back of an end means nothing: the index
sets it to the front of the other end, so a warp into a sector that is not `Loaded` counts shut
like any portal into one, and no sector lists a warp among its links: views and light look for the
warps of a sector on their own, and bakes do not look through one. `test/assets/portal/warp.flecs`
is a demo.

### Dormant ends and dialing

A portal with the same sector on both sides is no opening: the index skips it, and warns unless
its `back` is set. What stands in it still belongs to that sector alone. An end that names its own
front as its back is a dormant warp end, skipped without a warning, and it becomes a warp once a
portal links to it. Several dormant ends and one gate that names one of them in `PortalLink` make a
dial: setting the gate's `PortalLink` at run time rebuilds the index, the end it named before
goes dormant again.
Give the gate the same `back` as its front, so it is dormant too while its link is 0.

```
bay_a {
  Portal
  AreaRect: {size: {1.1, 2.1}, normal: {0, 0, -1}}
  PortalSides: {front: bay_a_sector, back: bay_a_sector}
}
bay_b {
  Portal
  AreaRect: {size: {1.1, 2.1}, normal: {0, 0, -1}}
  PortalSides: {front: bay_b_sector, back: bay_b_sector}
}
gate {
  Portal
  AreaRect: {size: {1.1, 2.1}, normal: {0, 0, 1}}
  PortalSides: {front: hall, back: hall}
  PortalLink: {portal: bay_a}
  PortalDoor: {auto_open: true, status_lamp: true}
}
```

A `PortalDoor` on the gate stays shut until the dialed sector is `Loaded`, and its lamp shows that
sector's state. A `PortalSensor` on a warp end also notices actors within its radius of the
other end, so the door stays open for a walker that went through and comes back.
`etc/scenes/portal/gate_screen.flecs` is a dial screen; portal_bunker's corridor gate leads into
coincident bays of the freighter's container (`portal_bunker/freighter/container`), into the
cargo ship's wheelhouse (`portal_bunker/cargo_ship/deckhouse`), a room that is not streamed, and
into a town and an orbital dock, worlds apart (below).

To close the gate set its `PortalLink.portal` to 0 (in a script, from an `entity` prop that holds 0,
as a number does not convert): it is dormant again, so a `PortalDoor` on it shuts, its lamp
red, and its screen goes dark. The far sector then unloads after its `unload_after`;
`request: Release` ([streaming.md](streaming.md)) unloads it as soon as nothing wants it, never under an actor in it or
while another opening shows it. The dial screen's CLOSE does both, and its DIAL takes a release back.
Both first hold the door shut with `PortalDoor.locked` and wait until `open` is 0, so the gate never
switches or unloads its far sector in sight.

Coincident destinations can share one door out of them: a plain portal whose `back` is the room
outside and whose `front` follows the dial. The dial screen takes a door per destination
(`doors`, 0 for none) and sets that portal's `PortalSides.front` to the dialed sector, which rebuilds
the index like a new link. The bays leave by one `PortalDoor` into the freighter's hold, so there
is one panel, not one per bay; the wheelhouse has none, and dialing it leaves the door as it was.

### A world apart

A destination may be a world of its own where another already stands: a sector with `SectorApart`.
The point lookup (`box_view_sector_at`, and the sector found where an actor, a view, a light or a
picking ray stands) never finds it, so nothing walks, falls or flies into it, and an actor in it
stays in it wherever it goes, past its outline too: it is entered and left only through its portals
and warps, and for streaming an actor in it occupies only it.

The sky shows over it as over the outdoors and the scene's ambient lights it. Under the scene's sun
its `SectorLight.sun` is unshadowed, and what it owns casts no sun shadow in any view of the
outdoors, so it never shades the place it shares. To give it a sun and a sky of its own, see below.
Particles, like shapes, draw only in the views that see the sector of their emitter, and the water
and ladders a walker finds are, like what it collides with, those its sector admits.

```
town_world {
  Sector
  AreaVolume: {shape: [{-60, -60}, {60, -60}, {60, 60}, {-60, 60}], height: 60}
  SectorLight: {sun: 1}
  SectorApart
  StreamingSource: {file: "etc/scenes/portal_bunker/worlds/town_content.flecs", unload_after: 10}
  meadow { Position: {0, 0.74, 0}; Box: {120, 0.4, 120} }
  warp {
    Position: {0, 2.09, 24}
    Portal
    AreaRect: {size: {2.2, 2.2}, normal: {0, 0, 1}}
    PortalSides: {front: town_world, back: town_world}
  }
}
```

portal_bunker's gate dials one where the bunker stands, `portal_bunker/worlds/town`: the town
scene's streets (`assets.Town`) streamed from a file onto a meadow. Give such a world a floor out to
its outline: an actor that walks off it falls, but stays in it.

A `DirectionalLight`, `Atmosphere`, `CloudLayer` or `TimeOfDay` such a sector owns counts only for
the views whose eye is in it, in place of those of the scene; one it owns none of stays the scene's.
A sun of its own shadows it, with what the sector owns as the only casters.

```
town_world {
  town_sun { Rotation: {0.42, 2.45, 0}; DirectionalLight: {intensity: 9.4}; Rgb: {255, 226, 190} }
  town_sky { Atmosphere: {sun: town_sun} }
  LightSettings: {
    enabled: true, depth_prepass: true, atmosphere: true,
    environment: {source: town_sky, intensity: 1}
  }
}
```

The town has a late afternoon that stands still whatever the island's hour.

A `LightSettings` on a sector stands in for `View.lighting` in every view whose eye is in the sector:
the window view of a walker in it, and what is seen of it through a warp, which is drawn as a view of
its own, so each side of the gate has its own sky. Nothing is chosen per pixel, so it costs nothing where it is not
used, and a view that has no atmosphere to draw is cheaper. It replaces the settings as a whole, and
its fields start at 0: set `enabled` and `depth_prepass`.

```
cosmos_stars { EnvironmentImage: {path: "etc/scenes/spaceship/assets/starfield.hdr"} }
cosmos {
  Sector
  AreaVolume: {shape: [{-150, -140}, {150, -140}, {150, 150}, {-150, 150}], height: 90}
  SectorLight: {sun: 1}
  SectorApart
  LightSettings: {
    enabled: true, depth_prepass: true,
    environment: {source: cosmos_stars, intensity: 0.035, background: true}
  }
  sun { Rotation: {0.85, -2.5, 0}; DirectionalLight: {intensity: 4.2} }
}
```

Without `atmosphere` there is no sky, cloud, sun disc or haze; `environment.background` draws the
stars instead. `scene` can name another `Scene` to light the sector from, but see the limits below.
portal_bunker's second world, `portal_bunker/worlds/cosmos`, is the spaceship scene's orbital dock
lit by suns of its own.

### Crossing

The transform of the pair, `T = end_b * flip * end_a^-1` (the flip turns half way about the up
axis of the opening), is kept per end in f64 and made again after the movers are placed. A
`PortalActor` whose path in a frame passes the front of an open end inside its rectangle goes
through it: its `Position`, the yaw of its `Rotation`, its `Velocity` and the velocity of its
first person or camera controller go through `T`, and its `InSector` becomes the sector the warp
leads to, in the same frame and without bouncing back.

In a sector a mover carries (a ship under way) the path of an actor, for warps and for the doors
it follows its sector through, is taken on the mover: its place on the mover a frame ago and now,
both put where the index has the mover. In world space the ship's travel between frames put the
start of the path past a bay's warp end (the walker never warped) or beside a hatch (a frame in
the outdoors).

### Looking through

A view with `CullSettings.portals` looks through an open warp as through any open portal, only from
another place: the eye and the planes of the opening are taken through `T`, and the traversal goes
on in the sector the warp leads to (`box_portal_traverse_warp`). No texture stands in between, so a
warp needs no screen, camera or `Surface`, and looks the same from any angle, in any view and at any
scale of the window. That holds for the view of a `Surface` too, such as a CCTV feed.

What is seen through a warp is a view of its own in the packet (`box_render_portals_through`): it has
the lens, the settings and the target of the view it is seen in, and the sector, `LightSettings`,
sun and sky of where it leads. It draws only inside the opening, in stencil regions of its own, and
the opening is then closed again as a surface at its place, so glass, fog and what stands before the
warp draw over it as over a wall. Bloom, tone mapping and the other effects on the finished image run
once, over both sides.

The moved eye stands behind the far end, so the view is cut at the plane of that end
(`box_portal_warp_clip`): nothing between the eye and the far end shows, but for the actors
(`PortalActor`) that stand in the opening, which are seen whole. While the eye is within two
near distances of the opening, the opening is drawn that far behind its place, so the near plane does
not cut it away as the eye crosses.

An opening is a rectangle. For a round warp hide its corners behind a ring or frame, as the
portal_bunker gate and bays do; crossing still tests the rectangle. A shut warp draws nothing: what
stands behind the opening shows, so close the bore with a door or a disc. Tag a disc and a ring near
the floor `box.spatial.Ignore`, or the walker bumps into them.

### Light

A `PointLight` or `SpotLight` that reaches the front of an open warp, from its own sector or through
one open portal of it, shines out of the other end: it lights there what the opening lets through,
from where `T` takes it. So does the sun of the place a warp leads from: the `DirectionalLight` the
apart sector owns, else the outdoors' sun, and none where the `SectorLight.sun` of an apart
sector is 0. As between plain portals, light passes two openings in a row at most, the warp counted.

With `ShadowSettings.enabled` and `Scene.punctual_shadows` what comes through casts shadows, of what
stands on either side: a lamp when it has `shadows`, the sun always. Such a light takes two of the 64
tiles of the shadow atlas, and at most 8 lights of a scene get them, the nearest first; the others
shine through without shadows.

### Limits

- A view looks through two warps in a row; a third is not drawn, as if shut.
- What is seen through a warp is drawn as one more view, with its own culling and sun shadows. A view
  and all it sees through warps share 64 stencil regions; a warp that gets none is left out.
- An orthographic view does not look through warps, nor does one without `CullSettings.portals`.
- Light passes one warp, not two in a row, and a lamp shines through four warps at most. It lights
  surfaces, lit particles and `FogVolume`s, but not grass or the fog of a sector. Ambient, baked and
  bounced light do not pass. Sound does ([audio.md](audio.md#sound-in-sectors)).
- Light cookies and the shadows of clouds do not pass with the sun, and what stands more than 200
  units before the opening casts no shadow of it through the warp.
- A lamp within 2 cm of the plane of the opening shines through it without shadows.
- Crossing turns only the yaw of `Rotation`: a tilted warp gives a walker no roll.
- `Position` and `Velocity` are taken as world values: right for scene roots, not for an entity
  whose parent turns.
- Thrown bodies cross only as `PortalActor`s with a `Velocity`.
- An apart sector has sun shadows only under a sun of its own, and grass casts none there. A plain
  sector inside its outline takes the scene's sun when the eye is in it, and neither casts nor
  receives the shadows of the apart sector's sun.
- `LightSettings.scene` on a sector lights the whole view from that scene, so point and spot lights in
  the sector, which are in the scene around it, light nothing there. The settings go with the sector
  of the eye: a sector seen from it through a plain portal is lit by them too.
- Mirrors, reflection probes and baked light do not look through warps, and where sectors share a
  position they show one of them ([sectors.md](sectors.md#mirrors-probes-and-baked-light)). A room
  joined to two sectors at one position shows the nearer one, or the first.
- A `StarField` or a `PlanetAtmosphere` of the scene shows over an apart sector, whatever its
  `LightSettings`.
