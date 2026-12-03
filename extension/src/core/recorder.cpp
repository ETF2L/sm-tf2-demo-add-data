// Copyright 2026 ETF2L Contributors, Dave

#include "core/recorder.h"

#include <utility>
#include <vector>

namespace add {

namespace {

std::string JoinNames(const std::vector<DemoName> &names)
{
	std::string joined;
	for (const DemoName &name : names) {
		if (!joined.empty())
			joined += ", ";
		joined += "\"" + name.Text() + "\"";
	}
	return joined;
}

} // namespace

Declaration Recorder::Declare(const DemoName &name, int keyLimit, bool isStateful)
{
	if (tables_.IsDeclared(name))
		return Declaration{DeclareResult::NameTaken, nullptr};
	if (engine_.EngineHasTable(name))
		return Declaration{DeclareResult::EngineHasTable, nullptr};
	return Declaration{DeclareResult::Declared, tables_.Declare(name, keyLimit, isStateful)};
}

void Recorder::Forget(const DeclaredTable *table)
{
	reportedNoRoom_.erase(table->id);
	reportedStateOnly_.erase(table->id);
	tables_.Remove(table);
}

WriteResult Recorder::Write(DeclaredTable &table, const DemoName &key, const RecordData &data)
{
	if (table.state && !table.state->Apply(key, data)) {
		ReportNoRoom(table, key);
		return WriteResult::NoRoomForKey;
	}
	if (!TakesRecords())
		return WriteResult::NotRecording;

	switch (session_->recording.Add(engine_.RecordingTick(), table.id, key, data)) {
	case AddResult::Added:
		return WriteResult::Written;
	case AddResult::NotInDemo:
		return WriteResult::NotInDemo;
	case AddResult::NoRoomForKey:
		if (table.state)
			return KeepForNextDemo(table, key);
		ReportNoRoom(table, key);
		return WriteResult::NoRoomForKey;
	}
	return WriteResult::NotInDemo;
}

AddEventResult Recorder::AddEvent(int tick, EventBits event)
{
	RewriteCollector *collector = Collecting();
	if (!collector)
		return AddEventResult::NotRecording;
	if (tick < 0 || tick > engine_.RecordingTick())
		return AddEventResult::TickOutOfRange;
	switch (collector->AddEvent(DemoEvent{tick, std::move(event)})) {
	case CollectResult::Kept:
		return AddEventResult::Added;
	case CollectResult::RefusedForFirstTime:
		listener_.LogError("The recording already has " + std::to_string(kMaxEventsPerRecording) +
		               " events, further ones are dropped (logged once per recording)");
		break;
	case CollectResult::Refused:
		break;
	}
	return AddEventResult::TooManyEvents;
}

AddPoseResult Recorder::AddPose(const DemoPose &pose)
{
	RewriteCollector *collector = Collecting();
	if (!collector)
		return AddPoseResult::NotRecording;
	if (pose.Tick() < 0 || pose.Tick() > engine_.RecordingTick())
		return AddPoseResult::TickOutOfRange;
	switch (collector->SetPose(pose)) {
	case CollectResult::Kept:
		return AddPoseResult::Set;
	case CollectResult::RefusedForFirstTime:
		listener_.LogError("The recording already has " + std::to_string(kMaxPosesPerRecording) +
		               " poses, further ones are dropped (logged once per recording)");
		break;
	case CollectResult::Refused:
		break;
	}
	return AddPoseResult::TooManyPoses;
}

void Recorder::OnStartRecording(std::string demoPath)
{
	listener_.RecordingStarting(demoPath);
	requestedPath_ = std::move(demoPath);
}

void Recorder::OnFrameHeader(uint8_t command, int tick)
{
	if (command == demo::kStop) {
		End();
		return;
	}
	if (requestedPath_ && command == demo::kSignon) {
		Begin();
		return;
	}
	if (!session_)
		return;

	if (session_->stage == Stage::FirstSignon) {
		session_->recording.WriteTables(tick);
		session_->stage = Stage::Signon;
	}
	session_->recording.OnEngineFrame(command);
}

void Recorder::OnFrameHeaderWritten(uint8_t command)
{
	if (!session_ || session_->stage != Stage::Signon || command != demo::kSyncTick)
		return;
	session_->stage = Stage::Live;
	reportedNoRoom_.clear();
	reportedStateOnly_.clear();
	WriteStates(engine_.RecordingTick());
	listener_.RecordingStarted();
}

void Recorder::Shutdown()
{
	if (session_)
		session_->recording.Flush();
	const RewriteCollector *lost = Collecting();
	if (lost && !lost->IsEmpty())
		listener_.LogError("The demo " + lost->DemoPath() + " is not rewritten, its " +
		               std::to_string(lost->EventCount()) + " events and " + std::to_string(lost->PoseCount()) +
		               " poses are lost: the extension unloaded during its recording");
	requestedPath_.reset();
	session_.reset();
	stopping_.reset();
}

std::optional<std::string> Recorder::CurrentDemoPath() const
{
	if (stopping_)
		return stopping_->DemoPath();
	if (TakesRecords())
		return session_->rewrite.DemoPath();
	return std::nullopt;
}

RewriteCollector *Recorder::Collecting()
{
	if (stopping_)
		return &*stopping_;
	if (TakesRecords())
		return &session_->rewrite;
	return nullptr;
}

void Recorder::Begin()
{
	std::string demoPath = std::move(*requestedPath_);
	requestedPath_.reset();
	std::vector<const DeclaredTable *> candidates;
	std::vector<DemoName> engineNames;
	for (const DeclaredTable *table : tables_.InDeclarationOrder()) {
		if (engine_.EngineHasTable(table->name))
			engineNames.push_back(table->name);
		else
			candidates.push_back(table);
	}
	if (!engineNames.empty())
		listener_.LogError("The engine has string tables of these names on this map, they are not in this demo: " +
		               JoinNames(engineNames));

	int engineTableCount = engine_.EngineTableCount();
	session_.emplace(engine_, engineTableCount, candidates, std::move(demoPath));
	const std::vector<DemoName> &leftOut = session_->recording.LeftOut();
	if (!leftOut.empty())
		listener_.LogError("A demo holds " + std::to_string(kMaxTablesInDemo) + " string tables and the engine has " +
		               std::to_string(engineTableCount) +
		               "; these tables, declared last, are not in this demo: " + JoinNames(leftOut));
}

void Recorder::End()
{
	if (!session_)
		return;
	session_->recording.Flush();
	bool wasLive = session_->stage == Stage::Live;
	RewriteCollector rewrite = std::move(session_->rewrite);
	session_.reset();
	if (wasLive) {
		stopping_.emplace(std::move(rewrite));
		listener_.RecordingStopped();
		/* The extension may have shut down meanwhile, which dropped it. */
		if (!stopping_)
			return;
		rewrite = std::move(*stopping_);
		stopping_.reset();
	}
	if (rewrite.IsEmpty())
		return;
	/* The engine stops the recording to start one with the same file name;
	 * opening that name empties the file. */
	bool isFileReused = requestedPath_ == rewrite.DemoPath();
	if (isFileReused)
		listener_.RewriteDropped(rewrite.DemoPath(), kFileReusedReason);
	else
		listener_.RewriteDemo(std::move(rewrite).Take());
}

void Recorder::WriteStates(int tick)
{
	for (uint64_t id : session_->recording.TableIds()) {
		const DeclaredTable *table = tables_.Find(id);
		if (!table || !table->state)
			continue;
		for (const auto &[key, data] : table->state->Values())
			session_->recording.Add(tick, id, key, data);
	}
}

void Recorder::ReportNoRoom(const DeclaredTable &table, const DemoName &key)
{
	if (!reportedNoRoom_.insert(table.id).second)
		return;
	listener_.LogError("The table \"" + table.name.Text() + "\" already has its " + std::to_string(table.keyLimit) +
	               " keys, no room for \"" + key.Text() + "\" (logged once per table and recording)");
}

WriteResult Recorder::KeepForNextDemo(const DeclaredTable &table, const DemoName &key)
{
	if (reportedStateOnly_.insert(table.id).second)
		listener_.LogError("The table \"" + table.name.Text() + "\" already has its " +
		               std::to_string(table.keyLimit) + " keys in this demo, \"" + key.Text() +
		               "\" is kept in its state for the next demo (logged once per table and recording)");
	return WriteResult::StateOnly;
}

} // namespace add
