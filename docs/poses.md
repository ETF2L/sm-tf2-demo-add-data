# Entity poses

A pose is the position and angles of an entity at one demo tick. A plugin can set poses for ticks that have already
passed, and the demo then shows the entity there. On the server, the entity does not move.

## Why poses

Poses are for movement that is decided after the fact. The typical case is a camera: a director plugin plans a smooth
camera path for the last few seconds of the broadcast, and the demo should show the camera entity moving along that
path at the ticks the broadcast showed.

Poses only move the entity in the demo. They do not change what a viewer looks through: a viewer of the demo sees the
entity move, as any other entity. Showing the game from a camera entity's point of view is not part of this extension.

Like [game events](events.md), poses belong to ticks the engine has already written. The extension keeps them and puts
them into the demo [after the recording has stopped](rewrites.md). It writes them into the engine's own entity updates
in the demo, so the demo stays a normal demo that every player and parser can read.

## Setting a pose

```sourcepawn
float origin[3] = {100.0, 200.0, 64.0};
float angles[3] = {10.0, 90.0, 0.0};
DemoSetEntityPose(camera, demoTick, origin, angles);
```

`DemoSetEntityPose(entity, demoTick, origin, angles)` sets the entity's origin and angles at that tick.
`DemoSetEntityOrigin(entity, demoTick, origin)` sets only the origin; the entity keeps the angles the demo recorded.

Both also set the entity's simulation time (`m_flSimulationTime`) to that of the entity frame at the pose's tick (the
frame's server tick, not the demo tick).

Setting a pose again for the same entity and tick replaces the earlier one. It does not count against the limit a
second time.

## Which entities can be posed

The entity's class must have the network properties `m_vecOrigin`, `m_angRotation` and `m_flSimulationTime`, as plain
vectors and an integer. `prop_dynamic` has them.

**Players do not.** Their origin is split into separate properties, and a pose for a player cannot be written.

This rule has a sharp edge: one pose for an entity without these properties makes the rewrite leave out **every** pose
of that demo, even those of other plugins. The events still go in, and the error log says why the poses are missing.
Only pose entities you created or know the class of.

## Which ticks show a pose

A pose only shows on a tick that has an entity frame, and only if the entity exists at that tick. Two things decide
that:

- **Entity frames.** SourceTV writes the state of the entities (an entity frame) `tv_snapshotrate` times a second,
  which can be less often than every tick. A pose at a tick without an entity frame is skipped. Set a pose for every
  tick of a path, and the ticks with entity frames pick theirs. An entity that stands still gets its pose all the same:
  the extension adds an update for it to the frame.
- **Existence.** An entity that does not exist yet, or no longer, at a tick cannot be posed there. Create the entity
  before the first tick you pose it at, and keep it until after the last.

SourceTV demos contain every entity, whatever `tv_transmitall` is set to, so an entity that no player can see can still
be posed.

After the rewrite, SourceMod's normal log (`logs/L<date>.log`, not the error log) has a line that counts how many poses
went in and how many were skipped for each of these reasons.

## What happens between and after poses

The first entity frame without a pose that follows a posed one gives the entity its recorded values back. The extension
calls this a *hand-back*. So:

- After the last pose of a path, the entity jumps back to where the server had it.
- A gap in a path, a tick with an entity frame but no pose, shows the entity at its recorded place for that frame.

For a smooth path, give every tick of the path a pose.

## Example: a camera circling a player

The first snippet moves the camera with `DemoSetEntityPose`; the second only slides it, with `DemoSetEntityOrigin`.

This command circles a camera prop around the spot where the player stands now, over the last `<seconds>` seconds of
the demo given to the command:

```sourcepawn
Action Command_Orbit(int client, int args) {
	int now = DemoGetRecordingTick();
	int camera = EntRefToEntIndex(g_Camera);
	if (client == 0 || now == -1 || camera == INVALID_ENT_REFERENCE) {
		return Plugin_Handled;
	}
	float center[3];
	GetClientAbsOrigin(client, center);

	int ticks = RoundToFloor(GetCmdArgFloat(1) / GetTickInterval());
	int first = now > ticks ? now - ticks : 0;
	float origin[3];
	float angles[3];
	for (int tick = first; tick <= now; tick++) {
		/* One turn every ten seconds, 256 units out, looking at the center. */
		float turn = float(tick) * GetTickInterval() / 10.0 * 2.0 * FLOAT_PI;
		origin[0] = center[0] + 256.0 * Cosine(turn);
		origin[1] = center[1] + 256.0 * Sine(turn);
		origin[2] = center[2] + 64.0;
		angles[0] = 10.0;
		angles[1] = RadToDeg(turn) + 180.0;
		angles[2] = 0.0;
		DemoSetEntityPose(camera, tick, origin, angles);
	}
	return Plugin_Handled;
}
```

To move the camera in a straight line and keep the angles the demo recorded, set only its origin:

```sourcepawn
/* Slides the camera from `from` to `to` over the ticks first to last. */
void Slide(int camera, int first, int last, const float from[3], const float to[3]) {
	float origin[3];
	for (int tick = first; tick <= last; tick++) {
		float t = last > first ? float(tick - first) / float(last - first) : 1.0;
		for (int i = 0; i < 3; i++) {
			origin[i] = from[i] + (to[i] - from[i]) * t;
		}
		DemoSetEntityOrigin(camera, tick, origin);
	}
}
```

The camera must exist at every tick it gets a pose for, so the plugin creates it when the map starts. The complete
plugin is in [Examples](examples.md#orbit-camera-poses-for-a-camera-prop).

## What the result means

Both natives return a `DemoPoseResult`:

| Result                    | Meaning                                                                                                                                  |
|---------------------------|------------------------------------------------------------------------------------------------------------------------------------------|
| `DemoPose_Set`            | The pose goes into the demo when the recording has stopped.                                                                              |
| `DemoPose_NotRecording`   | No recording takes poses: SourceTV is not recording, the extension was loaded during the recording, or `OnDemoRecordingStopped` is over. |
| `DemoPose_TickOutOfRange` | The tick is before 0 or after the recording's current demo tick.                                                                         |
| `DemoPose_TooMany`        | The recording already has 1048576 poses and this one is for a new entity and tick. Logged once per recording.                            |

These are native errors instead of results:

- an entity index outside 0 to 2047,
- an origin coordinate that is not finite or whose magnitude is above 16384,
- an angle that is not finite or whose magnitude is 11796480 degrees or more.

`DemoPose_Set` does not yet promise that the pose shows in the demo; see [Which ticks show a pose](#which-ticks-show-a-pose).

## When poses are accepted

Poses are accepted at the same times as events: from `OnDemoRecordingStarted` until the end of
`OnDemoRecordingStopped`. `DemoGetRecordingTick()` returns the newest tick a pose can have.

## Limits

| What                | Limit                                                                                                      |
|---------------------|------------------------------------------------------------------------------------------------------------|
| Poses per recording | 1048576 (`DEMO_MAX_POSES`), one per entity and tick; about two entities at 66 ticks a second for two hours |
| Entity index        | 0 to 2047                                                                                                  |
| Origin coordinates  | -16384 to 16384                                                                                            |
| Angles              | magnitude below 11796480 degrees                                                                           |
| Ticks               | 0 to the current demo tick                                                                                 |
