// Copyright 2026 ETF2L Contributors, Dave
//
// The demo format as far as the extension writes and rewrites it: the
// header and the frame commands of demo protocol 3, numbered as the engine's
// demoformat.h numbers them, and the net messages of network protocol 24 it
// encodes, with the widths of their fields and the limits these widths set.
// sm/demo_writer.cpp checks the commands and the header against the engine's
// own definitions. Without SourceMod or the engine.

#ifndef DEMO_ADD_DATA_CORE_DEMO_FORMAT_H
#define DEMO_ADD_DATA_CORE_DEMO_FORMAT_H

#include <cstddef>
#include <cstdint>

namespace add {

/* Demo protocol 3: a header, then frames. A frame is its command and an
 * int32 tick, followed by what the command carries; all integers are
 * little-endian. */
namespace demo {

/* The frame commands. A signon or packet frame carries the command info,
 * the sequence info and sized data; a console command, data tables or
 * string tables frame sized data; a user command frame an int32 and sized
 * data; a sync tick frame nothing. The stop frame ends the demo. */
constexpr uint8_t kSignon = 1;
constexpr uint8_t kPacket = 2;
constexpr uint8_t kSyncTick = 3;
constexpr uint8_t kConsoleCommand = 4;
constexpr uint8_t kUserCommand = 5;
constexpr uint8_t kDataTables = 6;
constexpr uint8_t kStop = 7;
constexpr uint8_t kStringTables = 8;

/* The header: its magic, the demo protocol, the network protocol and, among
 * others, the number of frames. */
constexpr char kMagic[8] = {'H', 'L', '2', 'D', 'E', 'M', 'O', '\0'};
constexpr int32_t kDemoProtocol = 3;
constexpr size_t kHeaderBytes = 1072;
constexpr size_t kProtocolOffset = 8;
constexpr size_t kNetworkProtocolOffset = 12;
constexpr size_t kFrameCountOffset = 1064;

/* A frame's command and tick. */
constexpr size_t kFrameHeaderBytes = 5;
/* The command info of a signon or packet frame: the view of the recording
 * client. */
constexpr size_t kCommandInfoBytes = 76;
/* The sequence info of a signon or packet frame: the incoming and the
 * outgoing sequence number, an int32 each. */
constexpr size_t kSequenceInfoBytes = 8;
/* What a signon or packet frame carries before its sized data. */
constexpr size_t kPacketInfoBytes = kCommandInfoBytes + kSequenceInfoBytes;

} // namespace demo

/* Network protocol 24: the messages the extension encodes, each a message
 * type followed by its fields, packed bit by bit. */
namespace net {

constexpr int32_t kProtocol = 24;
constexpr int kMessageTypeBits = 6;

constexpr uint32_t kSvcCreateStringTable = 12;
constexpr uint32_t kSvcUpdateStringTable = 13;
constexpr uint32_t kSvcGameEvent = 25;

/* svc_UpdateStringTable: the table id, and the length of its entries in
 * bits. */
constexpr int kTableIdBits = 5;
constexpr int kUpdateLengthBits = 20;
/* The length of an entry's data in bytes. */
constexpr int kDataLengthBits = 14;
/* svc_GameEvent: the length of its event in bits. */
constexpr int kEventLengthBits = 11;

} // namespace net

/* A playing client holds at most as many string tables as the table id
 * numbers. */
constexpr int kMaxTablesInDemo = 1 << net::kTableIdBits;
/* The longest event an svc_GameEvent carries, in bits. */
constexpr size_t kMaxEventBits = (1u << net::kEventLengthBits) - 1;

} // namespace add

#endif // DEMO_ADD_DATA_CORE_DEMO_FORMAT_H
