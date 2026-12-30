# Controllers

Input-driven movers for cameras and first-person bodies. Module `box.controllers`
(`BoxControllersImport`, imports `box.types`, `box.transform`, `box.input`,
`box.physics`). A controller reads
the `ActionState` of named actions in its action scope, never a device: remap by editing the
`Binding` of those actions or by pointing the controller at your own scope.

## Components

| Component | Key fields (defaults) | What it does |
|---|---|---|
| `CameraController` | `speed` 40, `boost` 5, `acceleration` 6, `deceleration` 18, `turn` (`speed` 1.5, `acceleration` 5, `deceleration` 15, `sensitivity` 0.003, `invert_y`), `boost_yaw` 0.33, `zoom` 3, `actions` (`box.controllers.camera`), `collide` false, `radius` 0.25 | Free-fly camera. Writes `velocity`, `angular_velocity` |
| `FirstPersonController` | `speed` 4, `crouch_speed` 2, `fly_speed` 10, `boost` 4, `jump` 5, `gravity` 18, `eye` 1.7, `crouch_eye` 0.9, `ground` 0, `radius` 0.3, `step` 0.3, `run_speed` 0 (Fast ignored), `climb` 0 (climbing jumps off steep slopes), `climb_slope` 1.4, `ladder_speed` 2, `swim_speed` 0.45, `swim_jump` 3.5, `swim_depth` 1.3, `swim_step` 3.2, `acceleration` 0 (snap), `physics` (move among `RigidBody` entities with the Box3D character mover, and push them), `turn` (`speed` 1.5, `acceleration` 5, `deceleration` 15, `sensitivity` 0.003, `invert_y`), `actions` (`box.controllers.first_person`), `flying` | Walking body with gravity, jump, crouch, fly toggle. Writes `velocity`, `angular_velocity`, `height`, `grounded`, `crouched`, `climbable`, `climbed`, `climbing`, `swimming` |
| `DriveSeat` | `place`, `exit` {2, 0, 0}, `reach` 2.5, `driver` (written) | Seat a first-person controller drives from: the movement actions write the `DriveControls` of the entity, `Jump` brakes. With a `Gearbox`, `Up` and `Down` shift gears, `Back` brakes and `Jump` is the handbrake. Without one they are the lift, for a `RotorPilot` or `Wing`. In both cases bind `Use` to a key other than `Up`. |
| `Climbable` | tag, on a shape or an ancestor, inherited through IsA | A first person controller touching it climbs it like a ladder: Forward up, Back down at `ladder_speed`, Forward steps off at the top |
| `TriangleCollider` | tag, on a mesh shape | A moving `RigidBody` collides with the triangles of the mesh instead of its convex hull |
| `VesselRoute` | `path` (closed `Path3D`), `stop` 0, `wait`, `pivot`, `cruise` 5, `accel` 0.3, `lookahead` 10 | The autopilot steers a `RigidBody` with a `Propeller` and a rudder along the route by its `DriveControls`, moors it at the stop, and steers back onto it when a driver lets go |
| `VesselHull` | `outline` (`Path2D`), `bottom`, `top` | Keeps the water outside away from bodies inside |
| `VesselStatus` | `mode` (`VesselStopped`, `VesselCruising`, `VesselSteered`), `distance`, `wait`, `to_stop`, `heading`, `x`, `z`, `stuck`, `backoff`, `placed` | State of a `VesselRoute`, written every frame |

Both imply `Position` and `Rotation` and write them (local space) with `ecs_modified`.
Defaults come from the component constructor, so `CameraController: {speed: 12}` keeps the rest.

## Default actions

| Action (under scope) | Camera key | First person key |
|---|---|---|
| `Forward` / `Back` / `Left` / `Right` | W / S / A / D | W / S / A / D |
| `Up` / `Down` | E / Q | E / Q (free flight only) |
| `Fast` | ShiftLeft (+ child binding `ShiftRight`) | same (flight boost) |
| `Look` | MouseRight (hold, cursor turns) | MouseRight |
| `TurnLeft` / `TurnRight` / `TurnUp` / `TurnDown` | arrow keys | arrow keys |
| `Jump` | - | Space |
| `Crouch` | - | CtrlLeft |
| `Fly` | - | F (toggles `flying`) |
| `Use` | - | E (gets in or out of a `DriveSeat`) |
| `Automatic` / `Boost` | - | no key (switch a `Gearbox` between automatic and manual, fire a `Booster` from a `DriveSeat`) |
| `Grab` / `Throw` | - | no key (pick up a dynamic `RigidBody` or put it down, charge a throw while held; with a `Grabber`) |
| `YawLeft` / `YawRight` | - | no key (rudder of a `Wing` from a `DriveSeat`) |

Scopes: `box.controllers.camera`, `box.controllers.first_person`. The actions of a scope are
disabled (do not bind, are not listed) while no controller uses that scope.

## Flecs script

```flecs
using box.transform
using box.camera
using box.input
using box.controllers

camera {
  Position: {0, 2.2, 7}
  Rotation: {-0.2, 0, 0}
  Camera: {fov: 60}
  CameraController: {speed: 12}
}

// Collide with the shapes of the camera's scene instead of flying through them
probe { Camera: {}; CameraController: {collide: true, radius: 0.4} }

player {
  Position: {0, 1.7, 5}           // the eye, not the feet
  Camera: {fov: 70}
  FirstPersonController: {}
}

// Own action scope: the controller looks up children by the action names above
my_keys {
  Forward { Action: {}; Binding: {key: Up} }
  Back { Action: {}; Binding: {key: Down} }
  Look { Action: {}; Binding: {key: MouseLeft} }
}
rig { Camera: {}; CameraController: {actions: my_keys} }
```

Missing actions in a custom scope are simply never held.

## Systems

| System | Phase |
|---|---|
| `CameraActionsActivate`, `FirstPersonActionsActivate` | `EcsPreFrame` (enable/disable the default scopes) |
| `VesselUpdate` (before the controllers) | `EcsOnUpdate` |
| `CameraControllerUpdate`, `FirstPersonControllerUpdate` | `EcsOnUpdate` |

## Behavior and gotchas

- Every enabled entity with a controller moves: several cameras with `CameraController` on the
  same scope all fly together. Disable the entity or remove the component on inactive cameras,
  or give each its own `actions` scope.
- Camera: Forward/Back/Left/Right move along the yaw in XZ, Up/Down along Y, the wheel pushes
  along the view (`zoom`). Velocity and turn ease at `e^-(rate*t)`; a rate of 0 never changes.
- Yaw is `Rotation.y`, kept in [-pi, pi] (a value set outside is rewritten next frame with an
  OnSet). Pitch is `Rotation.x`, clamped 0.05 rad short of vertical.
- `Look` adds the cursor delta of its `ActionState` times `turn.sensitivity` while held and stops on
  release. The wheel reads `Input.mouse.scroll`, which excludes the wheel over an `InputBlocker`.
- First person: `Position` is the eye. The body is a capsule from the feet to just above the eye
  that slides along shapes, stands on them, steps onto ledges up to `step` and only stands up
  when there is room. `ground` is a plane that holds the feet only where no shape is below.
- Collision uses the spatial index of the entity's render scene (`box_spatial_overlap_box`),
  with conservative advancement in steps of half the radius; the controlled entity's own shapes
  are ignored. A camera only collides with `collide: true`.
- The frame `dt` the controllers use is clamped to 0.5 s. A first person controller moves with
  the `GameClock` (it stands still while the clock is paused), or with the time of the world when
  the entity has `UnscaledTime`.

## Tests

```sh
bake3 run test/cpu/controller --local-env -- Camera   # also Collision, FirstPerson
```
