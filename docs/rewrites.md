# Rewrites and demo files

[Game events](events.md) and [entity poses](poses.md) belong to ticks the engine has already written. To get them into
the demo, the extension rewrites the demo file after the recording has stopped. This page explains when that happens,
how to tell when a demo is final, and what can go wrong.

If no plugin on the server adds events or poses, no demo is ever rewritten. A plugin that uploads, moves or deletes
demos should still follow [Waiting for a demo to be final](#waiting-for-a-demo-to-be-final), because any other plugin
may add them.

## Why it matters

A plugin that uploads, moves, compresses or deletes demos must not touch a demo while it is being rewritten. If it
uploads the demo too early, the upload lacks the events and poses. If it moves or deletes the file, the rewrite fails.

## What happens after a recording stops

1. SourceTV stops recording and the extension calls `OnDemoRecordingStopped`. Plugins can still add events and poses
   in this forward.
2. When the forward has returned, the extension decides: if the recording has events or poses, its demo is to be
   rewritten. From now on, `DemoIsRewritePending(path)` returns true for it. A demo without events and poses is left
   alone, and nothing further happens.
3. On the next game frame, when the engine has closed the file, a background thread reads the whole demo, puts the
   poses and events in, and writes the result to `<demo>.rewrite.tmp` next to it. It then replaces the demo with that
   file in one rename. The game keeps running meanwhile.
4. On a later game frame, the extension calls `OnDemoRewritten(path, success)`. `DemoIsRewritePending(path)` returns
   false from then on.

A rewrite takes about as long as reading and writing the demo file once. While it runs, the demo is in memory at least
twice, and more often when it has poses, so a long demo needs a few times its size in free memory for that moment.

## Waiting for a demo to be final

Whether a demo will be rewritten is only known after `OnDemoRecordingStopped` has returned, because other plugins can
still add events there. So ask one frame later:

```sourcepawn
/* g_DemoPath: the path this plugin started the recording with; see "The demo's path" below. */
char g_DemoPath[PLATFORM_MAX_PATH];
char g_Waiting[PLATFORM_MAX_PATH];

public void OnDemoRecordingStopped() {
	DataPack pack = new DataPack();
	pack.WriteString(g_DemoPath);
	RequestFrame(Frame_AfterStop, pack);
}

void Frame_AfterStop(DataPack pack) {
	pack.Reset();
	char path[PLATFORM_MAX_PATH];
	pack.ReadString(path, sizeof(path));
	delete pack;

	if (DemoIsRewritePending(path)) {
		strcopy(g_Waiting, sizeof(g_Waiting), path);   /* OnDemoRewritten comes later */
		return;
	}
	Upload(path);                                       /* final already */
}

public void OnDemoRewritten(const char[] path, bool success) {
	if (StrEqual(path, g_Waiting)) {
		g_Waiting[0] = '\0';
		Upload(path);
	}
}
```

During `OnDemoRecordingStopped` itself, `DemoIsRewritePending` always returns false, even for a demo that will be
rewritten.

`OnDemoRewritten` is only called for demos that were pending. A plugin that waits for it without checking
`DemoIsRewritePending` first waits forever for demos without events and poses.

The [match recorder example](examples.md#match-recorder-waiting-for-the-rewrite) is a complete plugin built on this
pattern.

## The demo's path

`DemoIsRewritePending` and `OnDemoRewritten` name a demo by the file name its recording was started with, relative to
the game directory (`tf/`). `tv_record` adds `.dem` to a name that has none, so:

| Command                 | Path              |
|-------------------------|-------------------|
| `tv_record demos/match` | `demos/match.dem` |
| `tv_record match.dem`   | `match.dem`       |

The comparison is an exact string comparison. `./demos/match.dem` or `demos//match.dem` do not match `demos/match.dem`.

`DemoGetRecordingPath` returns the path in this form from `OnDemoRecordingStarted` to the end of
`OnDemoRecordingStopped`, so a plugin that does not start the recordings itself can take it from there.

## When a rewrite fails

If the demo cannot be rewritten, it stays exactly as it was, without the events and poses. `OnDemoRewritten` reports
`success` as false, and SourceMod's error log says why, for example that the file could not be read or the disk is full.
The demo is still a complete, valid demo; only the added events and poses are missing.

Poses can fail on their own while the events still go in. Then `success` is true and the error log says why the poses are
missing. This also holds for a recording with poses but no events: `success` is true although nothing was added. The
reverse never happens: if the events are not in the demo, neither are the poses.

See [Troubleshooting](troubleshooting.md#rewrite-messages) for every message.

## When a rewrite is dropped

Three situations end a rewrite before it is done.

**A new recording on the same file.** Starting a recording on the file of a pending rewrite drops that rewrite. The
engine empties the file for the new recording, so the old demo and its events and poses are gone. `OnDemoRewritten`
reports false for the old demo, and the error log says `a new recording reuses the file`. This also holds for a rewrite
that has replaced the demo already but is not reported yet. Give every recording its own
file name, for example with a time stamp, to avoid this.

After such a report, the file at that path is the **new** recording. A plugin that handles demos must not upload, move
or delete it in response.

**The extension unloads, or the server shuts down.** A rewrite that is already running is finished: the demo gets its
events and poses, but `OnDemoRewritten` is not called for it; the log says
`The demo DEMO is rewritten, but not reported to plugins: the extension unloaded`. Rewrites still waiting are not done: their demos stay as
they were, `OnDemoRewritten` is not called for them either, and the error log names each one. A recording still running at that moment loses its events and poses; the error log names its
demo as well.

**A recording that another extension starts on the file being recorded.** The events and poses of the recording that
was running are dropped in the same way. `tv_record` itself refuses to start while SourceTV records, so this only happens with
extensions that call the engine directly.

## Files the rewrite uses

| File                 | When                                                                                                         |
|----------------------|--------------------------------------------------------------------------------------------------------------|
| `<demo>`             | Read whole, then replaced. On Linux it keeps its file permissions.                                           |
| `<demo>.rewrite.tmp` | Created next to the demo during the rewrite, renamed onto the demo at the end. Removed if the rewrite fails. |

The temp file is written and flushed to disk before the rename, so a crash leaves either the old or the new demo, never
a mix. On Linux, the directory is flushed after the rename; if that fails, the demo is rewritten but the error log warns
that the change may not survive a crash. On Windows, the rename is written through to the disk before it returns.

Windows does not let a file be replaced while another program has it open, which virus scanners do for a moment after a
file was written. The rewrite then tries again for up to 5 seconds before it fails. A plugin that waits for
`OnDemoRewritten` before it opens the demo never stands in its way.
