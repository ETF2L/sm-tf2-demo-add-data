// Copyright 2026 ETF2L Contributors, Dave

#include "sm/extension.h"

#include <igameevents.h>
#include <networkstringtabledefs.h>

namespace add {

DemoAddData g_DemoAddData;

namespace {

INetworkStringTableContainer *g_EngineTables = nullptr;
IGameEventManager2 *g_GameEvents = nullptr;

/* What SourceMod keeps behind an Event handle (core/EventManager.h,
 * EventInfo): the game event comes first. */
struct SourceModEventInfo {
	IGameEvent *event;
};

/* Logs the lines that tell what became of a rewrite. */
void LogLines(const std::vector<LogLine> &lines)
{
	for (const LogLine &line : lines) {
		if (line.severity == LogSeverity::Error)
			smutils->LogError(myself, "%s", line.text.c_str());
		else
			smutils->LogMessage(myself, "%s", line.text.c_str());
	}
}

void GameFrame(bool simulating)
{
	g_DemoAddData.OnGameFrame();
}

void ReleaseForward(IForward *&forward)
{
	if (forward)
		forwards->ReleaseForward(forward);
	forward = nullptr;
}

template <typename Object>
Object *ReadHandle(IPluginContext *context, cell_t handle, HandleType_t type, const char *typeName)
{
	HandleSecurity security(context->GetIdentity(), myself->GetIdentity());
	Object *object = nullptr;
	HandleError error =
		handlesys->ReadHandle(static_cast<Handle_t>(handle), type, &security, reinterpret_cast<void **>(&object));
	if (error != HandleError_None) {
		context->ReportError("Invalid %s handle %x (error %d)", typeName, handle, error);
		return nullptr;
	}
	return object;
}

} // namespace

bool DemoAddData::SDK_OnMetamodLoad(ISmmAPI *ismm, char *error, size_t maxlen, bool late)
{
	GET_V_IFACE_ANY(GetEngineFactory, g_EngineTables, INetworkStringTableContainer,
	                INTERFACENAME_NETWORKSTRINGTABLESERVER);
	GET_V_IFACE_CURRENT(GetEngineFactory, g_GameEvents, IGameEventManager2, INTERFACEVERSION_GAMEEVENTSMANAGER2);
	return true;
}

bool DemoAddData::SDK_OnLoad(char *error, size_t maxlength, bool late)
{
	char gameConfigError[256] = "";
	if (!gameconfs->LoadGameConfigFile("demo-add-data.games", &gameConfig_, gameConfigError,
	                                   sizeof(gameConfigError))) {
		smutils->Format(error, maxlength, "gamedata demo-add-data.games: %s", gameConfigError);
		return false;
	}

	recordingStarted_ = forwards->CreateForward("OnDemoRecordingStarted", ET_Ignore, 0, nullptr);
	recordingStopped_ = forwards->CreateForward("OnDemoRecordingStopped", ET_Ignore, 0, nullptr);
	ParamType rewrittenParams[] = {Param_String, Param_Cell};
	demoRewritten_ = forwards->CreateForward("OnDemoRewritten", ET_Ignore, 2, rewrittenParams);
	if (!handlesys->FindHandleType("GameEvent", &gameEventType_)) {
		SDK_OnUnload();
		smutils->Format(error, maxlength, "SourceMod's GameEvent handle type is missing");
		return false;
	}
	std::string missing = writer_.Install(gameConfig_, g_EngineTables, recorder_);
	if (!missing.empty()) {
		SDK_OnUnload();
		smutils->Format(error, maxlength, "%s (gamedata demo-add-data.games)", missing.c_str());
		return false;
	}

	HandleError typeError = HandleError_None;
	tableType_ = handlesys->CreateType("DemoTable", this, 0, nullptr, nullptr, myself->GetIdentity(), &typeError);
	if (!tableType_) {
		SDK_OnUnload();
		smutils->Format(error, maxlength, "cannot create the DemoTable handle type (error %d)", typeError);
		return false;
	}
	builderType_ = handlesys->CreateType("DemoRecord", this, 0, nullptr, nullptr, myself->GetIdentity(), &typeError);
	if (!builderType_) {
		SDK_OnUnload();
		smutils->Format(error, maxlength, "cannot create the DemoRecord handle type (error %d)", typeError);
		return false;
	}
	sharesys->AddNatives(myself, g_Natives);
	sharesys->RegisterLibrary(myself, "demoadddata");
	rewriter_.Start([this](const RewriteReport &report) { ReportRewrite(report); });
	smutils->AddGameFrameHook(&GameFrame);
	return true;
}

void DemoAddData::SDK_OnUnload()
{
	smutils->RemoveGameFrameHook(&GameFrame);
	recorder_.Shutdown();
	writer_.Remove();
	for (const RewriteReport &report : rewriter_.Stop())
		LogLines(DescribeUnreportedRewrite(report));
	ReleaseForward(demoRewritten_);
	ReleaseForward(recordingStarted_);
	ReleaseForward(recordingStopped_);
	if (tableType_)
		handlesys->RemoveType(tableType_, myself->GetIdentity());
	if (builderType_)
		handlesys->RemoveType(builderType_, myself->GetIdentity());
	tableType_ = 0;
	builderType_ = 0;
	if (gameConfig_)
		gameconfs->CloseGameConfigFile(gameConfig_);
	gameConfig_ = nullptr;
}

void DemoAddData::OnHandleDestroy(HandleType_t type, void *object)
{
	if (type == tableType_)
		recorder_.Forget(static_cast<DeclaredTable *>(object));
	else if (type == builderType_)
		delete static_cast<RecordBuilder *>(object);
}

Handle_t DemoAddData::CreateTableHandle(IPluginContext *context, DeclaredTable *table)
{
	return handlesys->CreateHandle(tableType_, table, context->GetIdentity(), myself->GetIdentity(), nullptr);
}

Handle_t DemoAddData::CreateBuilderHandle(IPluginContext *context)
{
	auto *builder = new RecordBuilder();
	Handle_t handle =
		handlesys->CreateHandle(builderType_, builder, context->GetIdentity(), myself->GetIdentity(), nullptr);
	if (handle == BAD_HANDLE)
		delete builder;
	return handle;
}

DeclaredTable *DemoAddData::ReadTable(IPluginContext *context, cell_t handle)
{
	return ReadHandle<DeclaredTable>(context, handle, tableType_, "DemoTable");
}

RecordBuilder *DemoAddData::ReadBuilder(IPluginContext *context, cell_t handle)
{
	return ReadHandle<RecordBuilder>(context, handle, builderType_, "DemoRecord");
}

IGameEventManager2 *DemoAddData::GameEvents() const
{
	return g_GameEvents;
}

IGameEvent *DemoAddData::ReadEvent(IPluginContext *context, cell_t handle)
{
	HandleSecurity security(context->GetIdentity(), nullptr);
	SourceModEventInfo *info = nullptr;
	HandleError error = handlesys->ReadHandle(static_cast<Handle_t>(handle), gameEventType_, &security,
	                                          reinterpret_cast<void **>(&info));
	if (error != HandleError_None || !info || !info->event) {
		context->ReportError("Invalid Event handle %x (error %d)", handle, error);
		return nullptr;
	}
	return info->event;
}

void DemoAddData::OnGameFrame()
{
	rewriter_.OnGameFrame();
}

void DemoAddData::RecordingStarting(const std::string &path)
{
	rewriter_.Cancel(path);
}

void DemoAddData::RecordingStarted()
{
	recordingStarted_->Execute(nullptr);
}

void DemoAddData::RecordingStopped()
{
	recordingStopped_->Execute(nullptr);
}

void DemoAddData::RewriteDemo(DemoRewrite rewrite)
{
	char absolutePath[PLATFORM_MAX_PATH];
	smutils->BuildPath(Path_Game, absolutePath, sizeof(absolutePath), "%s", rewrite.path.c_str());
	rewriter_.Queue(std::move(rewrite), absolutePath);
}

void DemoAddData::RewriteDropped(const std::string &path, const std::string &reason)
{
	rewriter_.Drop(path, reason);
}

void DemoAddData::LogError(const std::string &message)
{
	smutils->LogError(myself, "%s", message.c_str());
}

void DemoAddData::ReportRewrite(const RewriteReport &report)
{
	LogLines(DescribeRewrite(report));
	demoRewritten_->PushString(report.path.c_str());
	demoRewritten_->PushCell(report.Succeeded() ? 1 : 0);
	demoRewritten_->Execute(nullptr);
}

} // namespace add

SMEXT_LINK(&add::g_DemoAddData);
