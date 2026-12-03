/**
 * Copyright 2026 ETF2L Contributors, Dave
 *
 * Demo Add Data: writes records of plugins into the SourceTV demo that is
 * being recorded, as string tables only the demo holds.
 *
 * A plugin declares a table and writes records into it. Every record is in
 * the demo at the tick it was written in, with its key and its data; several
 * records of one tick, also with the same key, are all kept in their order.
 * A record written while SourceTV records no demo is dropped; a stateful
 * table keeps the last record of each key and writes them at the start of
 * every recording. Players and SourceTV spectators are sent nothing.
 *
 * Tables are created in a demo when its recording starts: every table
 * declared at that moment, in the order of their declaration, as many as
 * the demo has room for (32 string tables with the engine's, about 12 for
 * plugins). Declare in OnPluginStart; a table declared later, also after a
 * plugin reload, is in the next demo, not the running one.
 *
 * Table names and keys are folded to lower case (ASCII letters), as the game
 * client compares them without regard to case, and must be UTF-8. Name
 * tables "<plugin>/<table>", for example "inputs/commands".
 *
 * A plugin can also put game events into the demo at a demo tick that has
 * passed (DemoAddEvent), for example what a SourceTV director decided for
 * the broadcast, which lags tv_delay behind. The engine has written that
 * tick already, so the events are kept and put in after the recording
 * stopped: the demo is rewritten on a worker thread, with the events of a
 * tick right after the engine's frames of that tick, and OnDemoRewritten
 * tells when the demo is final. A game client plays them like the engine's
 * own events.
 *
 * In the same way a plugin puts entity poses into the demo at demo ticks
 * that have passed (DemoSetEntityPose, DemoSetEntityOrigin): the entity's
 * origin, angles and simulation time in the demo's own entity messages, for
 * example the planned path of a director's camera entity that SourceTV's
 * broadcast showed through the stvcameras extension. The frame after an
 * entity's last pose gives it its own values back.
 */

#if defined _demo_add_data_included
#endinput
#endif
#define _demo_add_data_included

/** The most bytes one record holds. */
#define DEMO_TABLE_MAX_DATA 16383

/** The most bytes a table name or a key has. */
#define DEMO_TABLE_MAX_NAME 255

/** The most keys a table can be declared with. */
#define DEMO_TABLE_MAX_KEYS 32768

/** The most events one recording keeps. */
#define DEMO_MAX_EVENTS 65536

/** The most poses one recording keeps (a pose replacing one of the same
 * entity and tick does not count again). */
#define DEMO_MAX_POSES 1048576

/** What became of a record. The extension's core uses the same numbers
 * (WriteResult in extension/src/core/recorder.h). */
enum DemoWriteResult {
	/** It is in the demo being recorded. */
	DemoWrite_Written = 0,
	/** SourceTV records no demo, or one whose start the extension did not
	 * see (it was loaded during the recording). */
	DemoWrite_NotRecording,
	/** The demo being recorded does not have the table: it was declared
	 * after the recording started, or the demo had no room for it. */
	DemoWrite_NotInDemo,
	/** The key is new and the table already has its maxKeys keys in this
	 * demo (or, for a stateful table, in its state). The record is dropped.
	 * Logged once per table and recording. */
	DemoWrite_NoRoomForKey,
	/** Only for a stateful table: the state took the record, but the key
	 * is new and the table already has its maxKeys keys in this demo (keys
	 * removed from the state still count there). The record is missing
	 * from this demo; the next demo starts with it. Logged once per table
	 * and recording. */
	DemoWrite_StateOnly,
};

/**
 * The bytes of one record, put together in order: numbers little-endian,
 * the lowest byte first. Make one in OnPluginStart and Reset it for every
 * record.
 */
methodmap DemoRecord < Handle {
	/** An empty record. */
	public native DemoRecord();

	/** Empties the record. */
	public native void Reset();

	/**
	 * Appends the lowest 8, 16 or 32 bits of value; a negative value as its
	 * two's complement.
	 *
	 * @error            The record would hold more than DEMO_TABLE_MAX_DATA
	 *                   bytes.
	 */
	public native void PutU8(int value);
	public native void PutU16(int value);
	public native void PutU32(int value);

	/**
	 * Appends value as a 32-bit IEEE float.
	 *
	 * @error            As PutU8.
	 */
	public native void PutF32(float value);

	/** The bytes the record holds. */
	property int Length {
		public native get();
	}
};

methodmap DemoTable < Handle {
	/**
	 * Declares a table. Its name belongs to the calling plugin until the
	 * handle is closed or the plugin unloads.
	 *
	 * @param name       The table's name in the demo, 1 to DEMO_TABLE_MAX_NAME
	 *                   bytes of UTF-8, not starting with a colon; folded to
	 *                   lower case.
	 * @param maxKeys    How many different keys the table holds in one demo,
	 *                   1 to DEMO_TABLE_MAX_KEYS; rounded up to a power of
	 *                   two, at least 2. Fewer keys make smaller records.
	 * @param stateful   Keep the last record of every key, also while nothing
	 *                   is recorded, and write them at demo tick 0 of every
	 *                   recording; an empty record removes its key. For
	 *                   values that hold until they change, such as cvars.
	 * @return           The table.
	 * @error            Invalid name or maxKeys, or a table of that name is
	 *                   already declared or is one of the engine's.
	 */
	public static native DemoTable Declare(const char[] name, int maxKeys = 64, bool stateful = false);

	/** True when the demo being recorded takes this table's records. */
	property bool InDemo {
		public native get();
	}

	/**
	 * Writes a record into the demo being recorded, at the current tick.
	 *
	 * @param key        The record's key, 1 to DEMO_TABLE_MAX_NAME bytes of
	 *                   UTF-8; folded to lower case.
	 * @param record     The record's bytes; the record is not changed.
	 * @return           What became of the record.
	 * @error            Invalid handle or key.
	 */
	public native DemoWriteResult Write(const char[] key, DemoRecord record);

	/**
	 * Writes a record whose data is a string, without its terminating zero.
	 *
	 * @param key        As Write.
	 * @param value      The record's text, up to DEMO_TABLE_MAX_DATA bytes.
	 * @return           What became of the record.
	 * @error            As Write, or a value that is too long.
	 */
	public native DemoWriteResult WriteString(const char[] key, const char[] value);

	/**
	 * Writes a record keyed by the user id of a client, the id of the demo's
	 * own userinfo table.
	 *
	 * @param client     A connected client.
	 * @param record     As Write.
	 * @return           What became of the record.
	 * @error            Invalid handle or a client that is not connected.
	 */
	public native DemoWriteResult WriteForClient(int client, DemoRecord record);

	/**
	 * Writes a string record keyed by the user id of a client.
	 *
	 * @error            As WriteForClient, or a value that is too long.
	 */
	public native DemoWriteResult WriteStringForClient(int client, const char[] value);
};

/**
 * True when SourceTV records a demo that takes records (one whose start the
 * extension saw, once the engine has written its signon).
 */
native bool DemoIsRecording();

/**
 * The current demo tick of the recording that takes events and poses, the
 * last tick DemoAddEvent, DemoSetEntityPose and DemoSetEntityOrigin take:
 * from the recording's start (OnDemoRecordingStarted) to the end of its
 * OnDemoRecordingStopped.
 *
 * @return		The demo tick, or -1 while no recording takes events.
 */
native int DemoGetRecordingTick();

/**
 * The demo file of the recording that takes events and poses, while
 * DemoGetRecordingTick tells its tick: from the recording's start
 * (OnDemoRecordingStarted) to the end of its OnDemoRecordingStopped. The
 * path has the form DemoIsRewritePending and OnDemoRewritten use.
 *
 * @param buffer	Takes the path.
 * @param maxlength	The buffer's size.
 * @return		False, with the buffer emptied, while no recording takes
 * 			events.
 */
native bool DemoGetRecordingPath(char[] buffer, int maxlength);

/**
 * Called when SourceTV has started recording a demo and records can be
 * written into it. The tables declared before the start are in the demo,
 * the stateful ones with their records. A record written here is at demo
 * tick 0, before anything the engine records.
 *
 * The forward runs inside the engine's start of the recording, with
 * tv_autorecord before the map's configs are executed. Do not start or stop
 * a recording from it.
 */
forward void OnDemoRecordingStarted();

/**
 * Called when the demo being recorded stops, after its last records were
 * written. Records written from here on are dropped. Events and poses are
 * still taken here; whether the demo is rewritten with them is decided when
 * the forward has returned, so DemoIsRewritePending tells it from the next
 * frame on (see there).
 */
forward void OnDemoRecordingStopped();

/** What became of an event. The extension's core uses the same numbers
 * (AddEventResult in extension/src/core/recorder.h). */
enum DemoEventResult {
	/** It goes into the demo when the recording has stopped. */
	DemoEvent_Added = 0,
	/** SourceTV records no demo, or one whose start the extension did not
	 * see; or the recording has stopped and its OnDemoRecordingStopped is
	 * over. */
	DemoEvent_NotRecording,
	/** The tick is before 0 or after the recording's current demo tick. */
	DemoEvent_TickOutOfRange,
	/** The recording already has DEMO_MAX_EVENTS events. Logged once per
	 * recording. */
	DemoEvent_TooMany,
	/** The event is longer than the 2047 bits a game event message carries. */
	DemoEvent_TooLong,
};

/**
 * Puts a game event into the demo being recorded at a demo tick that has
 * passed, or the current one; it is put in when the recording has stopped,
 * after the engine's frames of that tick. Several events of one tick keep
 * the order they were added in.
 *
 * Events are taken from the recording's start (OnDemoRecordingStarted) to
 * the end of its OnDemoRecordingStopped, where the last ones may still be
 * added. DemoGetRecordingTick gives the current demo tick.
 *
 * The event is copied; it stays the plugin's, which cancels it (or fires
 * it, if the game should have it too).
 *
 * @param event		An event of CreateEvent.
 * @param demoTick	The demo tick it belongs to.
 * @return		What became of it.
 * @error		Invalid event handle, or one the engine cannot serialize.
 */
native DemoEventResult DemoAddEvent(Event event, int demoTick);

/** What became of a pose. The extension's core uses the same numbers
 * (AddPoseResult in extension/src/core/recorder.h). */
enum DemoPoseResult {
	/** It goes into the demo when the recording has stopped. */
	DemoPose_Set = 0,
	/** As DemoEvent_NotRecording. */
	DemoPose_NotRecording,
	/** The tick is before 0 or after the recording's current demo tick. */
	DemoPose_TickOutOfRange,
	/** The recording already has DEMO_MAX_POSES poses and this one is of a
	 * new entity and tick. Logged once per recording. */
	DemoPose_TooMany,
};

/**
 * Puts an entity at an origin with angles in the demo being recorded, at a
 * demo tick that has passed or the current one, with the frame's tick as its
 * simulation time. It goes in when the recording has stopped, into the
 * entity's update in the demo's frame of that tick; ticks without a frame
 * with entities (SourceTV writes entity frames tv_snapshotrate times a second)
 * and ticks at which the entity does not exist are left out. The frame after the entity's last pose,
 * and after every gap, sends its own values again.
 *
 * Poses are taken while events are (see DemoAddEvent). A pose of an entity
 * and tick that already has one replaces it. The entity's class needs
 * m_vecOrigin, m_angRotation and m_flSimulationTime as vectors and an
 * integer, as prop_dynamic has; players do not (their origin is split). A
 * pose of an entity whose class lacks them makes the rewrite leave out
 * every pose of the demo, of all plugins; the events still go in. Whether
 * the poses are in is logged right before OnDemoRewritten is called.
 *
 * @param entity	The entity index.
 * @param demoTick	The demo tick of the pose.
 * @param origin	Where the entity is.
 * @param angles	Its angles.
 * @return		What became of it.
 * @error		Entity index not in [0, 2048), an origin coordinate
 * 			beyond 16384, an angle of magnitude 11796480 degrees or
 * 			more, or a value that is not finite.
 */
native DemoPoseResult DemoSetEntityPose(int entity, int demoTick, const float origin[3], const float angles[3]);

/**
 * As DemoSetEntityPose, but the entity keeps the demo's own angles.
 *
 * @param entity	The entity index.
 * @param demoTick	The demo tick of the pose.
 * @param origin	Where the entity is.
 * @return		What became of it.
 * @error		As DemoSetEntityPose.
 */
native DemoPoseResult DemoSetEntityOrigin(int entity, int demoTick, const float origin[3]);

/**
 * True while the demo at the path is to be rewritten with its events and
 * poses: from the stop of its recording, once its OnDemoRecordingStopped has
 * returned, until OnDemoRewritten was called for it. A demo of a recording
 * without events and poses is never pending. During OnDemoRecordingStopped
 * it is false, also for a demo that will be rewritten, since plugins may
 * still add events there.
 *
 * A plugin that uploads, moves or deletes demos asks from the next frame on
 * (RequestFrame in OnDemoRecordingStopped), and while it is true waits for
 * OnDemoRewritten before it touches the demo.
 *
 * A recording that starts on the file of a pending rewrite drops that
 * rewrite: the engine empties the file for the new demo, the events and
 * poses are lost and OnDemoRewritten reports false. So does a recording that
 * an extension starts on the file being recorded (tv_record refuses to start
 * while SourceTV records).
 *
 * @param path		The demo file as the engine records it, relative to the
 * 			game directory: the file name the recording was started
 * 			with (tv_record adds ".dem" when it has none).
 */
native bool DemoIsRewritePending(const char[] path);

/**
 * Called when the rewrite of a stopped demo is over, on a game frame. On
 * success it was rewritten; otherwise it stays as it was, or a new
 * recording has taken its file (see DemoIsRewritePending), and the reason is
 * in SourceMod's error log. The poses may be missing although the events
 * are in (the reason is in the error log then), never the other way round.
 * A demo with poses but no events whose poses cannot be put in is still
 * rewritten, unchanged, and reported as a success.
 *
 * When the extension unloads or the server quits, the rewrite running then
 * is finished, the others still pending are not done: those demos stay as
 * they were. None of them is reported here; the log names each. The events
 * and poses of a recording running then are lost, also logged with the
 * demo's name.
 *
 * @param path		The demo, as DemoIsRewritePending takes it.
 * @param success	Whether the demo was rewritten.
 */
forward void OnDemoRewritten(const char[] path, bool success);

public Extension __ext_demoadddata = {
	name = "Demo Add Data",
	file = "demoadddata.ext",
	autoload = 1,
#if defined REQUIRE_EXTENSIONS
	required = 1,
#else
	required = 0,
#endif
};

#if !defined REQUIRE_EXTENSIONS
public void __ext_demoadddata_SetNTVOptional() {
	MarkNativeAsOptional("DemoRecord.DemoRecord");
	MarkNativeAsOptional("DemoRecord.Reset");
	MarkNativeAsOptional("DemoRecord.PutU8");
	MarkNativeAsOptional("DemoRecord.PutU16");
	MarkNativeAsOptional("DemoRecord.PutU32");
	MarkNativeAsOptional("DemoRecord.PutF32");
	MarkNativeAsOptional("DemoRecord.Length.get");
	MarkNativeAsOptional("DemoTable.Declare");
	MarkNativeAsOptional("DemoTable.InDemo.get");
	MarkNativeAsOptional("DemoTable.Write");
	MarkNativeAsOptional("DemoTable.WriteString");
	MarkNativeAsOptional("DemoTable.WriteForClient");
	MarkNativeAsOptional("DemoTable.WriteStringForClient");
	MarkNativeAsOptional("DemoIsRecording");
	MarkNativeAsOptional("DemoGetRecordingTick");
	MarkNativeAsOptional("DemoGetRecordingPath");
	MarkNativeAsOptional("DemoAddEvent");
	MarkNativeAsOptional("DemoIsRewritePending");
	MarkNativeAsOptional("DemoSetEntityPose");
	MarkNativeAsOptional("DemoSetEntityOrigin");
}
#endif
