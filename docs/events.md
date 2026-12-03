# Game events

A plugin can put a game event into the demo at a tick that has already passed. When the demo is played back, the game
client handles the event at that tick as if the server had sent it then.

## Why events in the past

Some decisions are made later than the moment they belong to. The common case is a SourceTV director.

SourceTV broadcasts the game `tv_delay` seconds late. A caster or a director plugin watching that broadcast decides
"follow this player now", but "now" in the broadcast is `tv_delay` seconds in the past. The demo, however, is recorded
without the delay. To make the demo show the same camera work as the broadcast, the `hltv_chase` event has to go into
the demo `tv_delay` seconds earlier than the moment it was decided.

The engine has already written those ticks when the decision is made. So the extension keeps the event and puts it
into the demo [after the recording has stopped](rewrites.md).

## Adding an event

```sourcepawn
void FollowInDemo(int target, int demoTick) {
	Event chase = CreateEvent("hltv_chase", true);
	chase.SetInt("target1", target);
	chase.SetInt("target2", 0);
	chase.SetInt("distance", 96);
	chase.SetInt("theta", 30);
	chase.SetInt("phi", 20);
	chase.SetInt("ineye", 1);
	DemoAddEvent(chase, demoTick);
	chase.Cancel();
}
```

Create the event with `CreateEvent(name, true)`. The second argument, `force`, makes sure the event is created even if
nothing on the server listens for it.

`DemoAddEvent(event, demoTick)` copies the event. The event stays yours: `Cancel()` it when you are done, or `Fire()` it
if the game on the server should get it too. Forgetting both leaks the event.

## Choosing the tick

`demoTick` is a demo tick from 0 up to and including the current one. `DemoGetRecordingTick()` returns the current demo
tick, or -1 when no recording takes events.

To place an event a number of seconds back, convert the seconds to ticks with `GetTickInterval()`:

```sourcepawn
/* The demo tick the SourceTV broadcast shows right now. */
int BroadcastTick() {
	int now = DemoGetRecordingTick();
	if (now == -1) {
		return -1;
	}
	int delayTicks = RoundToFloor(FindConVar("tv_delay").FloatValue / GetTickInterval());
	return now > delayTicks ? now - delayTicks : 0;
}
```

A tick before 0 or after the current tick returns `DemoEvent_TickOutOfRange`.

## Where the event goes

The event goes into the demo right after the engine's frames of its tick, in a frame of its own. Several events of the
same tick keep the order in which they were added. Events can be added in any order of ticks; the extension sorts them
by tick.

The demo gets the event only once it is rewritten, after the recording stops. Until the rewrite, the demo file does not
contain the event. Plugins that handle demo files must wait for the rewrite; see [Rewrites and demo files](rewrites.md).

## When events are accepted

Events are accepted from `OnDemoRecordingStarted` until the end of `OnDemoRecordingStopped` of the same recording. The
stop forward is the last chance to add events. A plugin that collects its decisions and adds them in batches adds the
last batch there:

```sourcepawn
public void OnDemoRecordingStopped() {
	/* Decisions still held back belong to ticks of this demo: add them before it closes. */
	for (int i = 0; i < g_PendingTargets.Length; i++) {
		FollowInDemo(g_PendingTargets.Get(i), g_PendingTicks.Get(i));
	}
	g_PendingTargets.Clear();
	g_PendingTicks.Clear();
}
```

During `OnDemoRecordingStopped`, `DemoGetRecordingTick()` still returns the recording's last tick, but `DemoIsRecording()`
is already false. To know whether events are accepted, check `DemoGetRecordingTick() != -1`, not `DemoIsRecording()`.

## What the result means

`DemoAddEvent` returns a `DemoEventResult`:

| Result                     | Meaning                                                                                                                                   |
|----------------------------|-------------------------------------------------------------------------------------------------------------------------------------------|
| `DemoEvent_Added`          | The event goes into the demo when the recording has stopped.                                                                              |
| `DemoEvent_NotRecording`   | No recording takes events: SourceTV is not recording, the extension was loaded during the recording, or `OnDemoRecordingStopped` is over. |
| `DemoEvent_TickOutOfRange` | The tick is before 0 or after the recording's current demo tick.                                                                          |
| `DemoEvent_TooMany`        | The recording already has 65536 events. Logged once per recording.                                                                        |
| `DemoEvent_TooLong`        | The event is longer than 2047 bits, the most an event message carries.                                                                    |

An invalid event handle, or an event the engine cannot serialize, is a native error.

`DemoEvent_Added` does not yet promise that the event reaches the demo. The rewrite can still fail, for example when
the disk is full. `OnDemoRewritten` tells you the outcome.

## Which events make sense

Any game event the game knows can be added; it is serialized with the server's own event list. What the event does in
the demo is up to the client that plays it. These are the useful ones for SourceTV demos:

| Event          | Effect in demo playback                                                                |
|----------------|----------------------------------------------------------------------------------------|
| `hltv_chase`   | The SourceTV camera follows `target1` (an entity index), first person if `ineye` is 1. |
| `hltv_fixed`   | The SourceTV camera moves to a fixed position looking at a target.                     |
| `hltv_message` | Shows a text message on the spectator's screen.                                        |

The camera events only take effect for viewers who let the SourceTV director lead (`spec_autodirector 1` in the client),
which is the default.

Events that describe the game, such as `player_death`, also work, but tools that analyze demos will treat them as if
they really happened at that tick. Nothing in the demo tells an added event from one the server sent. Use [records](records.md) for data that is yours rather than the game's.

## Limits

| What                 | Limit                          |
|----------------------|--------------------------------|
| Events per recording | 65536 (`DEMO_MAX_EVENTS`)      |
| Length of one event  | 2047 bits, after serialization |
| Ticks                | 0 to the current demo tick     |

A long `hltv_message` text is the usual way to reach the length limit; an event with only numbers is far below it.
