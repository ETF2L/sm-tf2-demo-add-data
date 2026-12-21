// Copyright 2026 ETF2L Contributors, Dave

#include "sm/demo_writer.h"

#include <cstddef>
#include <utility>

#include <CDetour/detours.h>
#include <mathlib/vector.h>
#include <demofile/demoformat.h>
#include <networkstringtabledefs.h>

#include "core/demo_format.h"
#include "sm/extension.h"

namespace add {

static_assert(demo::kSignon == dem_signon && demo::kPacket == dem_packet && demo::kSyncTick == dem_synctick &&
                  demo::kConsoleCommand == dem_consolecmd && demo::kUserCommand == dem_usercmd &&
                  demo::kDataTables == dem_datatables && demo::kStop == dem_stop &&
                  demo::kStringTables == dem_stringtables,
              "the demo commands of core/demo_format.h are the engine's");

namespace {

constexpr bool IsEngineMagic()
{
	if (sizeof(demo::kMagic) != sizeof(DEMO_HEADER_ID))
		return false;
	for (size_t i = 0; i < sizeof(demo::kMagic); ++i) {
		if (demo::kMagic[i] != DEMO_HEADER_ID[i])
			return false;
	}
	return true;
}

} // namespace

static_assert(IsEngineMagic() && demo::kDemoProtocol == DEMO_PROTOCOL && demo::kHeaderBytes == sizeof(demoheader_t) &&
                  demo::kProtocolOffset == offsetof(demoheader_t, demoprotocol) &&
                  demo::kNetworkProtocolOffset == offsetof(demoheader_t, networkprotocol) &&
                  demo::kFrameCountOffset == offsetof(demoheader_t, playback_frames),
              "the demo header of core/demo_format.h is the engine's");
static_assert(demo::kCommandInfoBytes == sizeof(democmdinfo_t),
              "the command info of core/demo_format.h is the engine's, which CDemoFile::WriteCmdInfo writes whole");

namespace {

/* The engine's member functions, called as plain functions with the object
 * first. The Linux ABIs of both architectures and the 64-bit Windows ABI pass
 * it like that; 32-bit Windows passes it in ecx, as __thiscall. */
#if defined(_WIN32) && !defined(_WIN64)
#define ENGINE_MEMBER __thiscall
#else
#define ENGINE_MEMBER
#endif
using GetDemoFileFn = void *(ENGINE_MEMBER *)(void *recorder);
using GetRecordingTickFn = int (ENGINE_MEMBER *)(void *recorder);
using WriteCmdInfoFn = void (ENGINE_MEMBER *)(void *demoFile, democmdinfo_t &info);
using WriteSequenceInfoFn = void (ENGINE_MEMBER *)(void *demoFile, int sequenceIn, int sequenceOut);
using WriteRawDataFn = void (ENGINE_MEMBER *)(void *demoFile, const char *buffer, int length);

GetDemoFileFn g_GetDemoFile = nullptr;
GetRecordingTickFn g_GetRecordingTick = nullptr;
WriteCmdInfoFn g_WriteCmdInfo = nullptr;
WriteSequenceInfoFn g_WriteSequenceInfo = nullptr;
WriteRawDataFn g_WriteRawData = nullptr;

CDetour *g_StartRecordingDetour = nullptr;
CDetour *g_WriteCmdHeaderDetour = nullptr;

template <typename Function>
bool FindEngineFunction(IGameConfig *gameConfig, const char *name, Function &function)
{
	void *address = nullptr;
	if (!gameConfig->GetMemSig(name, &address) || !address)
		return false;
	function = reinterpret_cast<Function>(address);
	return true;
}

void DestroyDetour(CDetour *&detour)
{
	if (!detour)
		return;
	detour->Destroy();
	detour = nullptr;
}

} // namespace

} // namespace add

DETOUR_DECL_MEMBER2(CHLTVDemoRecorder_StartRecording, void, const char *, filename, bool, continuously)
{
	add::g_DemoAddData.Writer().OnStartRecording(this, filename);
	DETOUR_MEMBER_CALL(CHLTVDemoRecorder_StartRecording)(filename, continuously);
}

DETOUR_DECL_MEMBER2(CDemoFile_WriteCmdHeader, void, unsigned char, command, int, tick)
{
	add::g_DemoAddData.Writer().OnFrameHeader(this, command, tick);
	DETOUR_MEMBER_CALL(CDemoFile_WriteCmdHeader)(command, tick);
	add::g_DemoAddData.Writer().OnFrameHeaderWritten(this, command);
}

namespace add {

namespace {

/* The engine's WriteCmdHeader itself, past the detour. */
void WriteCmdHeader(void *demoFile, unsigned char command, int tick)
{
	auto *file = reinterpret_cast<CDemoFile_WriteCmdHeaderClass *>(demoFile);
	(file->*CDemoFile_WriteCmdHeaderClass::CDemoFile_WriteCmdHeader_Actual)(command, tick);
}

} // namespace

std::string DemoWriter::Install(IGameConfig *gameConfig, INetworkStringTableContainer *engineTables,
                                Recorder &recorder)
{
	engineTables_ = engineTables;
	recorder_ = &recorder;

	if (!FindEngineFunction(gameConfig, "CHLTVDemoRecorder::GetDemoFile", g_GetDemoFile))
		return "CHLTVDemoRecorder::GetDemoFile not found";
	if (!FindEngineFunction(gameConfig, "CHLTVDemoRecorder::GetRecordingTick", g_GetRecordingTick))
		return "CHLTVDemoRecorder::GetRecordingTick not found";
	if (!FindEngineFunction(gameConfig, "CDemoFile::WriteCmdInfo", g_WriteCmdInfo))
		return "CDemoFile::WriteCmdInfo not found";
	if (!FindEngineFunction(gameConfig, "CDemoFile::WriteSequenceInfo", g_WriteSequenceInfo))
		return "CDemoFile::WriteSequenceInfo not found";
	if (!FindEngineFunction(gameConfig, "CDemoFile::WriteRawData", g_WriteRawData))
		return "CDemoFile::WriteRawData not found";

	CDetourManager::Init(smutils->GetScriptingEngine(), gameConfig);
	g_StartRecordingDetour =
		DETOUR_CREATE_MEMBER(CHLTVDemoRecorder_StartRecording, "CHLTVDemoRecorder::StartRecording");
	if (!g_StartRecordingDetour)
		return "cannot detour CHLTVDemoRecorder::StartRecording";
	g_WriteCmdHeaderDetour = DETOUR_CREATE_MEMBER(CDemoFile_WriteCmdHeader, "CDemoFile::WriteCmdHeader");
	if (!g_WriteCmdHeaderDetour)
		return "cannot detour CDemoFile::WriteCmdHeader";
	g_StartRecordingDetour->EnableDetour();
	g_WriteCmdHeaderDetour->EnableDetour();
	return "";
}

void DemoWriter::Remove()
{
	DestroyDetour(g_StartRecordingDetour);
	DestroyDetour(g_WriteCmdHeaderDetour);
}

/* Before the engine's StartRecording: the file it opens is the name as
 * given (CDemoFile::Open; only tv_record adds .dem to a name without one). */
void DemoWriter::OnStartRecording(void *recorder, const char *filename)
{
	std::string path = filename ? filename : "";
	engineRecorder_ = recorder;
	demoFile_ = g_GetDemoFile(recorder);
	recorder_->OnStartRecording(std::move(path));
}

void DemoWriter::OnFrameHeader(void *demoFile, unsigned char command, int tick)
{
	if (demoFile == demoFile_)
		recorder_->OnFrameHeader(command, tick);
}

void DemoWriter::OnFrameHeaderWritten(void *demoFile, unsigned char command)
{
	if (demoFile == demoFile_)
		recorder_->OnFrameHeaderWritten(command);
}

void DemoWriter::WriteFrame(uint8_t command, int tick, int sequence, const std::vector<uint8_t> &messages)
{
	democmdinfo_t noView;
	WriteCmdHeader(demoFile_, command, tick);
	g_WriteCmdInfo(demoFile_, noView);
	g_WriteSequenceInfo(demoFile_, sequence, sequence);
	g_WriteRawData(demoFile_, reinterpret_cast<const char *>(messages.data()), static_cast<int>(messages.size()));
}

int DemoWriter::EngineTableCount()
{
	return engineTables_->GetNumTables();
}

bool DemoWriter::EngineHasTable(const DemoName &name)
{
	return engineTables_->FindTable(name.Text().c_str()) != nullptr;
}

int DemoWriter::RecordingTick()
{
	return g_GetRecordingTick(engineRecorder_);
}

} // namespace add
