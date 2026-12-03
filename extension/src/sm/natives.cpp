// Copyright 2026 ETF2L Contributors, Dave
//
// The natives of scripting/include/demo-add-data.inc. Everything a plugin
// passes is parsed here, so the recorder only ever sees valid names, keys
// and handles.

#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <igameevents.h>
#include <tier1/bitbuf.h>

#include "sm/extension.h"

namespace add {

namespace {

static_assert(sizeof(WriteResult) == sizeof(cell_t) && sizeof(AddEventResult) == sizeof(cell_t) &&
                  sizeof(AddPoseResult) == sizeof(cell_t),
              "the core's results are numbered as the include's enums and returned as they are");

/* Reads a name or key argument; reports a native error and returns nothing
 * when it cannot be in a demo. */
std::optional<DemoName> ReadName(IPluginContext *context, cell_t address, const char *what, bool isTableName)
{
	char *raw;
	context->LocalToString(address, &raw);
	DemoName::Parsed parsed = isTableName ? DemoName::ParseTableName(raw) : DemoName::ParseKey(raw);
	if (!parsed.name)
		context->ReportError("The %s \"%s\" %s", what, raw, DescribeNameError(parsed.error));
	return parsed.name;
}

/* The key of a client's records: its user id. */
std::optional<DemoName> ClientKey(IPluginContext *context, cell_t client)
{
	IGamePlayer *player = playerhelpers->GetGamePlayer(client);
	if (!player || !player->IsConnected()) {
		context->ReportError("Client %d is not connected", client);
		return std::nullopt;
	}
	return DemoName::ParseKey(std::to_string(player->GetUserId())).name;
}

/* Reads a key argument; reports a native error and returns nothing when it
 * cannot be in a demo. */
std::optional<DemoName> ReadKey(IPluginContext *context, cell_t address)
{
	return ReadName(context, address, "key", false);
}

/* Reads a string argument as a record's data, without its terminating
 * zero; reports a native error and returns nothing when it is too long. */
std::optional<RecordData> ReadStringData(IPluginContext *context, cell_t address)
{
	char *value;
	context->LocalToString(address, &value);
	size_t length = strlen(value);
	std::optional<RecordData> data = RecordData::Parse(std::vector<uint8_t>(value, value + length));
	if (!data)
		context->ReportError("A record holds at most %d bytes, not %d", static_cast<int>(kMaxDataBytes),
		                     static_cast<int>(length));
	return data;
}

/* The data of a DemoRecord argument; reports a native error and returns
 * nullptr when the handle is invalid. */
const RecordData *ReadRecordData(IPluginContext *context, cell_t handle)
{
	RecordBuilder *record = g_DemoAddData.ReadBuilder(context, handle);
	return record ? &record->Data() : nullptr;
}

/* The DemoTable.Write natives: the table is params[1], the key is read from
 * params[2] by readKey and the data from params[3] by readData, which report
 * a native error and return nothing when they cannot. */
template <typename KeyReader, typename DataReader>
cell_t WriteRecord(IPluginContext *context, const cell_t *params, KeyReader readKey, DataReader readData)
{
	DeclaredTable *table = g_DemoAddData.ReadTable(context, params[1]);
	if (!table)
		return 0;
	std::optional<DemoName> key = readKey(context, params[2]);
	if (!key)
		return 0;
	auto data = readData(context, params[3]);
	if (!data)
		return 0;
	return static_cast<cell_t>(g_DemoAddData.Recordings().Write(*table, *key, *data));
}

/* DemoTable DemoTable.Declare(const char[] name, int maxKeys, bool stateful) */
cell_t DemoTable_Declare(IPluginContext *context, const cell_t *params)
{
	std::optional<DemoName> name = ReadName(context, params[1], "table name", true);
	if (!name)
		return 0;
	int maxKeys = params[2];
	if (maxKeys < 1 || maxKeys > kMaxKeyLimit)
		return context->ThrowNativeError("maxKeys must be 1 to %d, not %d", kMaxKeyLimit, maxKeys);

	Declaration declaration = g_DemoAddData.Recordings().Declare(*name, RoundKeyLimit(maxKeys), params[3] != 0);
	switch (declaration.result) {
	case DeclareResult::NameTaken:
		return context->ThrowNativeError("The table \"%s\" is already declared", name->Text().c_str());
	case DeclareResult::EngineHasTable:
		return context->ThrowNativeError("The engine has a string table \"%s\"", name->Text().c_str());
	case DeclareResult::Declared:
		break;
	}
	Handle_t handle = g_DemoAddData.CreateTableHandle(context, declaration.table);
	if (handle == BAD_HANDLE) {
		g_DemoAddData.Recordings().Forget(declaration.table);
		return context->ThrowNativeError("Could not create a handle for the table \"%s\"", name->Text().c_str());
	}
	return static_cast<cell_t>(handle);
}

/* bool DemoTable.InDemo.get */
cell_t DemoTable_InDemo(IPluginContext *context, const cell_t *params)
{
	DeclaredTable *table = g_DemoAddData.ReadTable(context, params[1]);
	return table && g_DemoAddData.Recordings().IsInDemo(*table) ? 1 : 0;
}

/* DemoWriteResult DemoTable.Write(const char[] key, DemoRecord record) */
cell_t DemoTable_Write(IPluginContext *context, const cell_t *params)
{
	return WriteRecord(context, params, ReadKey, ReadRecordData);
}

/* DemoWriteResult DemoTable.WriteString(const char[] key, const char[] value) */
cell_t DemoTable_WriteString(IPluginContext *context, const cell_t *params)
{
	return WriteRecord(context, params, ReadKey, ReadStringData);
}

/* DemoWriteResult DemoTable.WriteForClient(int client, DemoRecord record) */
cell_t DemoTable_WriteForClient(IPluginContext *context, const cell_t *params)
{
	return WriteRecord(context, params, ClientKey, ReadRecordData);
}

/* DemoWriteResult DemoTable.WriteStringForClient(int client, const char[] value) */
cell_t DemoTable_WriteStringForClient(IPluginContext *context, const cell_t *params)
{
	return WriteRecord(context, params, ClientKey, ReadStringData);
}

/* DemoRecord.DemoRecord() */
cell_t DemoRecord_DemoRecord(IPluginContext *context, const cell_t *params)
{
	Handle_t handle = g_DemoAddData.CreateBuilderHandle(context);
	if (handle == BAD_HANDLE)
		return context->ThrowNativeError("Could not create a handle for a record");
	return static_cast<cell_t>(handle);
}

/* void DemoRecord.Reset() */
cell_t DemoRecord_Reset(IPluginContext *context, const cell_t *params)
{
	RecordBuilder *record = g_DemoAddData.ReadBuilder(context, params[1]);
	if (record)
		record->Reset();
	return 0;
}

cell_t PutInt(IPluginContext *context, const cell_t *params, int bytes)
{
	RecordBuilder *record = g_DemoAddData.ReadBuilder(context, params[1]);
	if (!record)
		return 0;
	if (!record->PutInt(static_cast<uint32_t>(params[2]), bytes))
		return context->ThrowNativeError("A record holds at most %d bytes", static_cast<int>(kMaxDataBytes));
	return 0;
}

/* void DemoRecord.PutU8(int value), PutU16, PutU32 */
cell_t DemoRecord_PutU8(IPluginContext *context, const cell_t *params)
{
	return PutInt(context, params, 1);
}

cell_t DemoRecord_PutU16(IPluginContext *context, const cell_t *params)
{
	return PutInt(context, params, 2);
}

cell_t DemoRecord_PutU32(IPluginContext *context, const cell_t *params)
{
	return PutInt(context, params, 4);
}

/* void DemoRecord.PutF32(float value) */
cell_t DemoRecord_PutF32(IPluginContext *context, const cell_t *params)
{
	RecordBuilder *record = g_DemoAddData.ReadBuilder(context, params[1]);
	if (!record)
		return 0;
	if (!record->PutFloat(sp_ctof(params[2])))
		return context->ThrowNativeError("A record holds at most %d bytes", static_cast<int>(kMaxDataBytes));
	return 0;
}

/* int DemoRecord.Length.get */
cell_t DemoRecord_Length(IPluginContext *context, const cell_t *params)
{
	RecordBuilder *record = g_DemoAddData.ReadBuilder(context, params[1]);
	return record ? static_cast<cell_t>(record->Data().Bytes().size()) : 0;
}

/* bool DemoIsRecording() */
cell_t DemoIsRecording(IPluginContext *context, const cell_t *params)
{
	return g_DemoAddData.Recordings().TakesRecords() ? 1 : 0;
}

/* int DemoGetRecordingTick() */
cell_t DemoGetRecordingTick(IPluginContext *context, const cell_t *params)
{
	return g_DemoAddData.Recordings().CurrentTick();
}

/* bool DemoGetRecordingPath(char[] buffer, int maxlength) */
cell_t DemoGetRecordingPath(IPluginContext *context, const cell_t *params)
{
	std::optional<std::string> path = g_DemoAddData.Recordings().CurrentDemoPath();
	context->StringToLocalUTF8(params[1], params[2], path ? path->c_str() : "", nullptr);
	return path ? 1 : 0;
}

/* DemoEventResult DemoAddEvent(Event event, int demoTick) */
cell_t DemoAddEvent(IPluginContext *context, const cell_t *params)
{
	IGameEvent *event = g_DemoAddData.ReadEvent(context, params[1]);
	if (!event)
		return 0;

	/* bf_write wants its buffer aligned to and sized in whole dwords. */
	alignas(uint32_t) uint8_t buffer[MAX_EVENT_BYTES] = {};
	bf_write out(buffer, sizeof(buffer));
	bool isSerialized = g_DemoAddData.GameEvents()->SerializeEvent(event, &out);
	if (out.IsOverflowed())
		return static_cast<cell_t>(AddEventResult::TooLong);
	if (!isSerialized)
		return context->ThrowNativeError("The event \"%s\" cannot be serialized", event->GetName());
	size_t bitCount = static_cast<size_t>(out.GetNumBitsWritten());
	std::optional<EventBits> bits =
		EventBits::Parse(std::vector<uint8_t>(buffer, buffer + (bitCount + 7) / 8), bitCount);
	if (!bits)
		return static_cast<cell_t>(AddEventResult::TooLong);
	return static_cast<cell_t>(g_DemoAddData.Recordings().AddEvent(params[2], std::move(*bits)));
}

/* A float[3] argument. */
Vec3 ReadVector(IPluginContext *context, cell_t address)
{
	cell_t *cells;
	context->LocalToPhysAddr(address, &cells);
	return Vec3{sp_ctof(cells[0]), sp_ctof(cells[1]), sp_ctof(cells[2])};
}

/* Reports a native error that names the vector of a pose and its values. */
cell_t ThrowVectorError(IPluginContext *context, const char *what, const Vec3 &vector, PoseError error)
{
	return context->ThrowNativeError("The %s (%f, %f, %f) %s", what, vector.x, vector.y, vector.z,
	                                 DescribePoseError(error));
}

/* Reports a native error that names the part of the pose that is wrong,
 * with its values. */
cell_t ThrowPoseError(IPluginContext *context, int entity, const Vec3 &origin, const std::optional<Vec3> &angles,
                      PoseError error)
{
	switch (error) {
	case PoseError::EntityOutOfRange:
		return context->ThrowNativeError("Entity index %d %s", entity, DescribePoseError(error));
	case PoseError::OriginOutOfRange:
		return ThrowVectorError(context, "origin", origin, error);
	case PoseError::AnglesOutOfRange:
		return ThrowVectorError(context, "angles", *angles, error);
	case PoseError::None:
		break;
	}
	return context->ThrowNativeError("The pose of entity %d %s", entity, DescribePoseError(error));
}

/* Parses the pose of a DemoSetEntity native and keeps it; a native error when
 * it is invalid. */
cell_t SetPose(IPluginContext *context, int entity, int tick, Vec3 origin, std::optional<Vec3> angles)
{
	DemoPose::Parsed parsed = DemoPose::Parse(entity, tick, origin, angles);
	if (!parsed.pose)
		return ThrowPoseError(context, entity, origin, angles, parsed.error);
	return static_cast<cell_t>(g_DemoAddData.Recordings().AddPose(*parsed.pose));
}

/* DemoPoseResult DemoSetEntityPose(int entity, int demoTick, const float origin[3], const float angles[3]) */
cell_t DemoSetEntityPose(IPluginContext *context, const cell_t *params)
{
	return SetPose(context, params[1], params[2], ReadVector(context, params[3]), ReadVector(context, params[4]));
}

/* DemoPoseResult DemoSetEntityOrigin(int entity, int demoTick, const float origin[3]) */
cell_t DemoSetEntityOrigin(IPluginContext *context, const cell_t *params)
{
	return SetPose(context, params[1], params[2], ReadVector(context, params[3]), std::nullopt);
}

/* bool DemoIsRewritePending(const char[] path) */
cell_t DemoIsRewritePending(IPluginContext *context, const cell_t *params)
{
	char *path;
	context->LocalToString(params[1], &path);
	return g_DemoAddData.Rewrites().IsPending(path) ? 1 : 0;
}

} // namespace

const sp_nativeinfo_t g_Natives[] = {
	{"DemoTable.Declare", DemoTable_Declare},
	{"DemoTable.InDemo.get", DemoTable_InDemo},
	{"DemoTable.Write", DemoTable_Write},
	{"DemoTable.WriteString", DemoTable_WriteString},
	{"DemoTable.WriteForClient", DemoTable_WriteForClient},
	{"DemoTable.WriteStringForClient", DemoTable_WriteStringForClient},
	{"DemoRecord.DemoRecord", DemoRecord_DemoRecord},
	{"DemoRecord.Reset", DemoRecord_Reset},
	{"DemoRecord.PutU8", DemoRecord_PutU8},
	{"DemoRecord.PutU16", DemoRecord_PutU16},
	{"DemoRecord.PutU32", DemoRecord_PutU32},
	{"DemoRecord.PutF32", DemoRecord_PutF32},
	{"DemoRecord.Length.get", DemoRecord_Length},
	{"DemoIsRecording", DemoIsRecording},
	{"DemoGetRecordingTick", DemoGetRecordingTick},
	{"DemoGetRecordingPath", DemoGetRecordingPath},
	{"DemoAddEvent", DemoAddEvent},
	{"DemoIsRewritePending", DemoIsRewritePending},
	{"DemoSetEntityPose", DemoSetEntityPose},
	{"DemoSetEntityOrigin", DemoSetEntityOrigin},
	{nullptr, nullptr},
};

} // namespace add
