// Copyright 2026 ETF2L Contributors, Dave
//
// The SourceMod layer of demoadddata: the handle types of tables and record
// builders, the forwards, the demo writer, the recorder it feeds, and the
// rewriter of stopped demos. The extension listens to the recorder: it tells
// the plugins of starts and stops, hands rewrites to the rewriter and logs.

#ifndef DEMO_ADD_DATA_SM_EXTENSION_H
#define DEMO_ADD_DATA_SM_EXTENSION_H

#include "core/system_demo_files.h"
#include "core/record_builder.h"
#include "core/recorder.h"
#include "core/rewriter.h"
#include "core/tables.h"
#include "sm/demo_writer.h"
#include "smsdk_ext.h"

class IGameEvent;
class IGameEventManager2;

namespace add {

class DemoAddData : public SDKExtension, public IHandleTypeDispatch, public RecorderListener {
public:
	bool SDK_OnLoad(char *error, size_t maxlength, bool late) override;
	void SDK_OnUnload() override;
	bool SDK_OnMetamodLoad(ISmmAPI *ismm, char *error, size_t maxlen, bool late) override;

	/* Closing a table's handle frees its name; closing a builder's frees it. */
	void OnHandleDestroy(HandleType_t type, void *object) override;

	/* RecorderListener */
	void RecordingStarting(const std::string &path) override;
	void RecordingStarted() override;
	void RecordingStopped() override;
	void RewriteDemo(DemoRewrite rewrite) override;
	void RewriteDropped(const std::string &path, const std::string &reason) override;
	void LogError(const std::string &message) override;

	DemoWriter &Writer() { return writer_; }
	Rewriter &Rewrites() { return rewriter_; }
	IGameEventManager2 *GameEvents() const;
	Recorder &Recordings() { return recorder_; }

	/* A handle for the plugin, or BAD_HANDLE. */
	Handle_t CreateTableHandle(IPluginContext *context, DeclaredTable *table);
	Handle_t CreateBuilderHandle(IPluginContext *context);
	/* The object behind a plugin's handle, or nullptr after a native error. */
	DeclaredTable *ReadTable(IPluginContext *context, cell_t handle);
	RecordBuilder *ReadBuilder(IPluginContext *context, cell_t handle);
	/* The game event behind a plugin's Event handle, or nullptr after a
	 * native error. */
	IGameEvent *ReadEvent(IPluginContext *context, cell_t handle);

	/* Every game frame: starts waiting rewrites and reports finished ones. */
	void OnGameFrame();

private:
	/* Logs what became of a rewrite and tells the plugins. */
	void ReportRewrite(const RewriteReport &report);

	DemoWriter writer_;
	Recorder recorder_{writer_, *this};
	SystemDemoFiles files_;
	Rewriter rewriter_{files_};
	IGameConfig *gameConfig_ = nullptr;
	HandleType_t tableType_ = 0;
	HandleType_t builderType_ = 0;
	/* SourceMod's own type of Event handles. */
	HandleType_t gameEventType_ = 0;
	IForward *recordingStarted_ = nullptr;
	IForward *recordingStopped_ = nullptr;
	IForward *demoRewritten_ = nullptr;
};

extern DemoAddData g_DemoAddData;
extern const sp_nativeinfo_t g_Natives[];

} // namespace add

#endif // DEMO_ADD_DATA_SM_EXTENSION_H
