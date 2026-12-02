// Copyright 2026 ETF2L Contributors, Dave
//
// The engine side of the recorder: two detours that only watch and the demo
// file's own write functions. CHLTVDemoRecorder::StartRecording tells which
// recorder and demo file are SourceTV's and that a recording begins, before
// the engine stops a running one and opens the new file; the demo file's
// WriteCmdHeader tells when the engine is about to write a frame and when a
// recording stops. The extension's frames are written with WriteCmdHeader,
// WriteCmdInfo, WriteSequenceInfo and WriteRawData, right before the engine's
// next frame.

#ifndef DEMO_ADD_DATA_SM_DEMO_WRITER_H
#define DEMO_ADD_DATA_SM_DEMO_WRITER_H

#include <cstdint>
#include <string>
#include <vector>

#include "core/recorder.h"
#include "smsdk_ext.h"

class INetworkStringTableContainer;

namespace add {

/* SourceTV's demo recording for the recorder: the detours tell it the
 * engine's events, and it writes the recorder's frames into the demo file. */
class DemoWriter : public DemoEngine {
public:
	/* Looks up the engine's functions and enables the detours, which tell
	 * the recorder the engine's events from now on. Returns what is missing,
	 * or an empty string. */
	std::string Install(IGameConfig *gameConfig, INetworkStringTableContainer *engineTables, Recorder &recorder);
	/* Removes the detours; the recorder is to be shut down before, while its
	 * pending records can still be written. */
	void Remove();

	/* Called by the detours. */
	void OnStartRecording(void *recorder, const char *filename);
	void OnFrameHeader(void *demoFile, unsigned char command, int tick);
	void OnFrameHeaderWritten(void *demoFile, unsigned char command);

	/* DemoEngine */
	void WriteFrame(uint8_t command, int tick, int sequence, const std::vector<uint8_t> &messages) override;
	int EngineTableCount() override;
	bool EngineHasTable(const DemoName &name) override;
	int RecordingTick() override;

private:
	Recorder *recorder_ = nullptr;
	INetworkStringTableContainer *engineTables_ = nullptr;

	/* SourceTV's recorder and its demo file, known once a recording started. */
	void *engineRecorder_ = nullptr;
	void *demoFile_ = nullptr;
};

} // namespace add

#endif // DEMO_ADD_DATA_SM_DEMO_WRITER_H
