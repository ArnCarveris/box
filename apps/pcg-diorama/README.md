# Brookvale and Meridian

This is a standalone WebGPU prototype for evaluating procedural authoring in Box. It uses JavaScript modules and WGSL. From the Box repository root, run

```sh
python3 -m http.server 8791 --bind 127.0.0.1 --directory apps/pcg-diorama
```

Open [Brookvale](http://localhost:8791/) or [Meridian](http://localhost:8791/?scene=metro) in a WebGPU browser. **Reset scene** restores the selected example. **Empty city** and **Empty village** clear the canvas and keep the current tool set. Edits live in memory. Undo and redo work across scene changes.

## Try a city block

1. In Meridian, click **Rules → Residential court**, **Retail terrace**, **Green verge**, **Vacant lot**, **Underpass**, **Rail yard** or **Service alley**. Click again to cycle through matches. Use **G** to explore from that viewpoint.
2. In **Plan**, choose **Park** with **P** or **Plaza** with **J**. Hover over open land to preview a fill. Click once to claim the connected ground around buildings and supports. The automatic lots yield to the new use. Delete it to restore them. The sample plaza is an independent object, **Plaza · 34**. A media tower creates no plaza on its own.
3. Try two parallel roads with a cross street near one end. Place a few buildings inside, then click the remaining ground with **Park**. Opposing streets can close the open end at their shared extent. In **Object**, adjust tree density and variation, or disable **Fill block** to set width, depth and rotation. Use the inspector menu to select a site hidden by later edits.
4. Switch to **Plan → Debug → Relationships**. Choose **Pocket park · 21 / 22**. Change **Use between buildings** to **Service alley**, **Vacant lot** or **Leave empty**, then undo. The override belongs to the building pair. Return to **Automatic** and move one tower to see the use change with the width of the gap.
5. Select **Rail · 3** in Plan. Drag a point out of the apartment buildings and inspect the portals. On **Road · 5**, Shift-drag a point up or down. Lower **Maximum grade** to spread a grade change over a longer run. The requested point height and the resolved deck height can differ.
6. Lower **Skyblock · 9** using **Underside**. The street below the transfer frame now needs a passage. Use **Debug → Reservations** and **Cut height** to inspect the contact.

6. In **Rules → Ramp junction**, cycle through both ends of **Ramp · 35**. Follow it from Road 5 under Highway 4 to Road 2. In **Plan**, drag a middle handle and inspect the openings on both roads.

## Draw your own interchange

1. Choose **Empty city** and **Plan**. Draw a long highway and a parallel street about 50 m apart. Each grid square covers 10 m.
2. Choose **Ramp** with **M**. Start over the highway, curve across the gap and finish on the street. Leave enough length to change height after the ramp clears both shoulders. A 9 m descent at 20% grade takes at least 45 m of climbing or descending road, plus the two merges.
3. Watch the preview for both host IDs and elevations. If the requested connection is too short, the editor displays a warning and cancels the stroke. Either end can be drawn first. Drag a ramp endpoint onto a different road to reconnect it. Move interior handles to shape the ramp and use Shift-drag on those handles to set elevations.
4. Try the same layout with a rail crossing overhead. Look for a clear opening on the joining side, an uninterrupted opposite barrier, and piers outside the traffic lanes.

## Try the village

Brookvale retains the original 47 authored objects. Click a rule to find an example. Draw a path across a wall or river. Change the width, height or point elevations of a wall. Move a house into a second roof and inspect the red contact lines in Debug. Raise a tower beside a building to test support selection. Switch **Detail set** to see another use of the same layout.

## Controls

- Brookvale has an 88 × 64 m build area. Meridian has a 440 × 440 m build area. Use **Plan** in Meridian to see its boundary, or zoom out to work on the outskirts.
- After placing a building, use **Object** to resize it. Meridian buildings go up to 120 m wide, 100 m deep and 60 floors. Circular Media towers use a single diameter. Brookvale houses go up to 24 m wide and 20 m deep with 20 m walls. Village towers go up to 16 m across with 24 m walls. Roof rise is set separately.
- Select and drag an object to move it. Q and E rotate structures and fixed park or plaza footprints. In the village use the Snap control for road and wall alignment.
- Drag to draw a spline. Hold **Shift** while drawing to make the stroke straight from its starting point. Release Shift before finishing to restore the freehand stroke.
- In Meridian, use **Road** or **Highway** near an endpoint of the same type. Start there or finish there to extend the existing route. The existing width, grade and authored heights stay with the route. Undo removes the whole extension.
- Draw back to the first handle to close a loop. You can also drag one end onto the other if three distinct points will remain. **Object → Closed loop** closes or reopens a spline with at least three points.
- Select a spline to reveal handles. Double-click to insert a point. Shift-drag an adjustable point to change its height. Attached ramp endpoints take their height from the host. Delete removes the selected point or object.
- Right-drag to orbit, Shift-right-drag to pan and scroll to zoom. O switches projection. Meridian also has Edit, Plan, Street, Rail and Skyline views.
- G enters or leaves first person. Click for mouse look. WASD moves, Q and E change elevation, Shift increases speed and Esc exits. This camera can fly through geometry.

## Read the solver

**Debug** stays open while selecting objects. Click **Object** to return to editing fields.

| View | What to look for |
| --- | --- |
| Relationships | City contacts, source links, usable land, fitted props, and paths with access points. Village openings, splines, rule sites and roof contours. |
| Reservations | Ground and overhead volumes. Select an object to isolate the claims. Cut height clips the render and its shadows. Zero turns clipping off. |
| Conflicts | Rejected city regions and fittings. Choose an entry to see the causes. A rejected candidate can have a successful smaller replacement. |
| Performance | CPU build time, batches rebuilt, geometry size, changed buffer uploads, instances skipped and main pass triangles. |
| Packed ORM | Red is ambient occlusion, green is roughness and blue is metalness. Separate grayscale views isolate each channel. |

See [Box implementation notes](BOX.md) for the geometry contracts, cache boundaries, measurements and remaining limits.
