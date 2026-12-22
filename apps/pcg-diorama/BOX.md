# What the prototype tests for Box

The important new authoring operation is to derive an editable use for the space between objects. Parks and plazas are explicit requests. Nearby geometry can produce service alleys, pocket parks, vacant lots, rail yards and maintenance areas under raised roads. Authored and automatic uses share a region representation, clearance tests and a renderer. Each use has its own placement rules.

## Geometry contracts

| Operation | Prototype use | Contract for Box |
| --- | --- | --- |
| Convex planar regions | Rotate a footprint, intersect roofs, subtract roads and piers, inset a plantable area | Ordered world-space loops, signed area, edge offsets, point tests with margins, and zero or more result loops |
| Connected parcels | Fill land around buildings and piers, fence the perimeter and pick any part of a site | Group clipped convex cells by shared edge intervals. Keep exposed edges, holes, ownership and usable area. Test fitting clearance against the exposed edges. |
| Surface contours | Locate a nest at a roof meeting and draw the contact in Debug | Clip the projected pairs of planar facets. Interpolate the zero of their height difference along cell edges. Preserve both owners. |
| Loft and beveled extrusion | Flared viaduct piers, roof caps, tree crowns and stair treads | Corresponding ordered rings with equal vertex counts. Caps assume a convex loop. Skip a bevel if the inset changes topology. |
| Periodic spline | Enclose a block, extend a street or close a fence | Store distinct knots, a closed flag, per-span straightness and per-knot elevations. Wrap the seam in tangent, offset and grade calculations. |
| Side connection | Attach either end of a ramp to an existing road | Resolve a host ID, station, side, vertical profile and opening interval. Trim each edge of the joining deck and reserve the mouth for merging. |
| Spatial field | Blend planted ground, ballast, paving and contact darkening | A sampled world-space field can drive materials and propose uses. Keep collision and ownership in geometric regions. |
| Profile sweep | Bridge handrails and flared public paths | A sampled spine with a changing cross section, mitered horizontal offsets and optional vertex deformation |
| Parametric patch | Fit a subdivided canopy to the kiosk frame | A surface evaluator with independent UV mapping and subdivision counts |
| Instanced strips | Pavement, lane paint, curbs, parapets and rail bands | Four world corners, two UV limits, color, material and exclusion group. Reconstruct two triangles in the vertex stage. |

The shared functions live in [primitives.js](primitives.js). The sweeps assume a horizontal projection and the contours assume single-valued height surfaces. Arbitrary 3D frames, concave caps with holes and coplanar contact patches would require additional work. Pixel exclusions still operate in the visible, reflection and shadow passes. The prototype does not generate CSG solids.

## How an edit propagates

1. Resolve route profiles and intersections, then compute openings, transfer supports, bridges and piers in [metro.js](metro.js). The grade limit applies after local clearance requirements. The user can inspect the resulting height independently of the requested height.
2. Register polygon footprints with a vertical interval, role and source IDs in a spatial hash. Adaptive runs approximate curved and graded route envelopes. The grid limits the candidate set. Polygon clipping determines the usable shape.
3. In [parcels.js](parcels.js), align a search frame with the closest ground street. Find road crossings along each axis and use paired road extents to cap an open block. Fall back to a gap, a setback or the tool dimensions where boundaries are missing. Subtract occupied ground and retain the connected component containing the click. When a later edit covers the seed, surviving pieces can still share the same authored site.
4. In [spaces.js](spaces.js), allocate authored sites before building-pair overrides, narrow automatic alleys and gardens, then evaluate the remaining land. Each claim reserves the accepted cells. Fit a path between edge sockets, link nearby sidewalks and route around plaza fountains when there is room. Reject fittings that violate pedestrian or overhead clearance. [salvage.js](salvage.js) assembles the storage and maintenance kits. Material flags control the wire mesh and foliage masks in the visible, reflection and shadow passes.
5. Retain IDs for source pairs, generated regions and local fitting slots. Debug shows dependencies, transit contacts, height reservations and rejected candidates. A split park retains the same authored ID. Its fragment suffixes follow area rank and can change as fragments resize.
6. Build only changed mesh batches. The city caches its route and structure layout separately from parks and facade variation. The village caches ground, architecture, fittings, vegetation and selection. Building movement can invalidate multiple neighboring batches. A flower edit reuses the village ground, architecture and vegetation.

## Ground between structures

[infill.js](infill.js) measures distance to the closest two building footprints, the street curb and elevated corridors. A flood from outside identifies enclosed ground. Sixteen directional sweeps estimate how much of the surroundings is occupied. This lets an almost enclosed block with a small gap still read as part of the city. Distance falloff softens the outer edge.

A 512 × 512 RGBA8 map covers 512 m in each direction, including a margin around the 440 × 440 m build area. The channels carry vegetation, gravel, pavement and darkening. The CPU filters transitions and stamps contact patches under fittings and piers. The shader adds world-space noise, blends materials and reduces reflections on planted or loose ground. The surface persists through narrow wedges and around bends even if there is no room for props. [Terrain shader](metro-shader.js)

Every 2 m the solver proposes a use and an owner. Runs with matching labels form candidate regions. The solver subtracts actual reservations, joins shared edges and uses the exposed boundary for clearance. These cells appear in Debug. They do not create visible slabs. The [fitting assemblies](commons.js) use stable world-space candidate positions, local orientation, height checks, façade setbacks and spacing. A successful anchor can request companions such as a garden bed next to a pergola, or cones next to a barrier. Transit fences follow the offset curve and leave access gaps.

| Nearby features | Expected result |
| --- | --- |
| Housing | Planted courts, shared tables, growing beds and bicycle stands |
| Hotel, market, office or media frontage | Paved terraces with umbrellas, kiosks, directories and seating |
| Plant or deep unused setback | Fenced storage, skips, pipes, rubble, pallets and weeds |
| Viaduct | Darker hardstanding, barrier groups, cones, drums and utility runs between supports |
| Rail | Ballast, track-aligned fences, electrical reels, cabinets and stacked rails |
| Open edges | Thickets, trees and low planting that fade into unclaimed ground |

To reproduce the open-block stress case, draw two arms of a V with Shift, extend one road from its tip and curve a raised rail around the open side. Leave a gap at the end and place a housing block and a hotel inside. Inspect the center and both sides of the rail in Plan. Cycle the court, terrace and rail rules at street level. Replace the interior with a manual park and undo. Check that only the authored park is removed and the same automatic fittings return.

## Ramp constraints

[strokes.js](strokes.js) combines an extension with the original road in a single history operation. [junctions.js](junctions.js) treats a ramp as a distinct narrow route. Endpoints refer to a normalized station on the host. The editor reprojects those references when extending the host. The solver samples both ramp edges against the road, cuts back the deck to the host edge, opens the corresponding curb and guardrail, and reserves the merge interval against furniture and supports. The usable grade run starts after the overlap. Overpasses elsewhere still participate in clearance checks. In the sample, Ramp 35 should produce two merge relationships and one grade-separated crossing.

## Rendering and measurements

[instancing.js](instancing.js) expands boxes, tapered tubes and strips using WebGPU vertex shaders. [render.js](render.js) keeps buffers resident, gives surviving batches stable exclusion indices, and updates changed runs of the light grid. The main pass culls bounded batches against the view frustum and skips distant thin details. The shadow pass retains those details. The city keeps its existing wet reflections and emissive signs.

[material.js](material.js) generates seven packed ORM tiles. Dominant-axis projection supplies texture coordinates. Both scenes use linear-space diffuse and GGX specular lighting, Schlick Fresnel, ambient light and a shadowed sun. Meridian also gathers up to eight lights per ground cell. These are synthetic material maps. The occlusion channel describes local surface variation. It does not measure scene-wide visibility.

The 35-object Meridian example produced 136 batches and about 14.1 MiB of vertex and instance data in a local geometry check. Repeating an unchanged build reused the spatial solution and all meshes. Editing park density, plaza variation or the use of the gap between 21 and 22 each rebuilt one mesh batch. The CPU number includes procedural evaluation and geometry preparation. Upload bytes include changed ground maps and exclude frame uniforms and static textures. Neither counter measures GPU frame time or total device memory.

## Remaining limits

- Spatial decisions run in JavaScript. Structural edits still recompute the city layout and some pair searches. The grid accelerates reservation queries, and the mesh cache limits emission and upload. A large-world implementation should propagate dirty bounds through a persistent spatial index and measure both CPU and GPU time.
- Routes are cached as whole splines. An edit to one control point can regenerate the whole route. The horizon, links and route batches have no fine-grained frustum bounds. Splitting by station ranges would make long routes cheaper to edit and draw.
- Public paths are local. The solver does not guarantee global pedestrian connectivity, legal access, or a complete collision-free simulation. Block inference searches up to 110 m per axis. Open corners and winding streets can leave ambiguous limits. Disable **Fill block** for a fixed, clipped footprint. Automatic land use is a local estimate. Cells smaller than the proposal spacing can receive surface coverage without fittings. Open land beyond the influence of the city remains available for construction.
- The ramp prototype handles individual merges. It does not simulate lane routing or validate vehicle turning radii. Tight switchbacks, overlapping mouths and host edits that leave insufficient rise distance require review. Select the ramp to see a grade conflict.
- Material and clearance previews are diagnostic. The cut plane exposes open mesh interiors. It does not cap them or change picking. Authored controls and overrides are stored in memory only.
