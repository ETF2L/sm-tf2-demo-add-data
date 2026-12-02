// Copyright 2026 ETF2L Contributors, Dave

#include "core/names.h"

#include <cstdint>

namespace add {

namespace {

/* The number of continuation bytes after a lead byte, or -1 for a byte that
 * cannot start a character. */
int ContinuationBytes(uint8_t lead)
{
	if (lead < 0x80)
		return 0;
	if (lead >= 0xC2 && lead <= 0xDF)
		return 1;
	if (lead >= 0xE0 && lead <= 0xEF)
		return 2;
	if (lead >= 0xF0 && lead <= 0xF4)
		return 3;
	return -1;
}

/* The allowed range of the first continuation byte, which rules out overlong
 * forms, surrogates and code points beyond U+10FFFF. */
bool IsValidSecondByte(uint8_t lead, uint8_t second)
{
	switch (lead) {
	case 0xE0:
		return second >= 0xA0 && second <= 0xBF;
	case 0xED:
		return second >= 0x80 && second <= 0x9F;
	case 0xF0:
		return second >= 0x90 && second <= 0xBF;
	case 0xF4:
		return second >= 0x80 && second <= 0x8F;
	default:
		return second >= 0x80 && second <= 0xBF;
	}
}

bool IsContinuation(uint8_t byte)
{
	return byte >= 0x80 && byte <= 0xBF;
}

std::string FoldAsciiCase(std::string_view raw)
{
	std::string folded(raw);
	for (char &c : folded) {
		if (c >= 'A' && c <= 'Z')
			c = static_cast<char>(c - 'A' + 'a');
	}
	return folded;
}

} // namespace

const char *DescribeNameError(NameError error)
{
	switch (error) {
	case NameError::None:
		return "valid";
	case NameError::Empty:
		return "is empty";
	case NameError::TooLong:
		static_assert(kMaxNameBytes == 255, "the text names kMaxNameBytes");
		return "is longer than 255 bytes";
	case NameError::NotUtf8:
		return "is not valid UTF-8";
	case NameError::ContainsZero:
		return "contains a zero byte";
	case NameError::LeadingColon:
		return "starts with a colon";
	}
	return "is invalid";
}

bool IsUtf8(std::string_view bytes)
{
	size_t i = 0;
	while (i < bytes.size()) {
		uint8_t lead = static_cast<uint8_t>(bytes[i]);
		int continuations = ContinuationBytes(lead);
		bool isCut = bytes.size() - i <= static_cast<size_t>(continuations);
		if (continuations < 0 || isCut)
			return false;
		if (continuations > 0 && !IsValidSecondByte(lead, static_cast<uint8_t>(bytes[i + 1])))
			return false;
		for (int k = 2; k <= continuations; ++k) {
			if (!IsContinuation(static_cast<uint8_t>(bytes[i + k])))
				return false;
		}
		i += 1 + continuations;
	}
	return true;
}

DemoName::Parsed DemoName::ParseKey(std::string_view raw)
{
	if (raw.empty())
		return Parsed{std::nullopt, NameError::Empty};
	if (raw.size() > kMaxNameBytes)
		return Parsed{std::nullopt, NameError::TooLong};
	if (raw.find('\0') != std::string_view::npos)
		return Parsed{std::nullopt, NameError::ContainsZero};
	if (!IsUtf8(raw))
		return Parsed{std::nullopt, NameError::NotUtf8};
	return Parsed{DemoName(FoldAsciiCase(raw)), NameError::None};
}

DemoName::Parsed DemoName::ParseTableName(std::string_view raw)
{
	if (!raw.empty() && raw.front() == ':')
		return Parsed{std::nullopt, NameError::LeadingColon};
	return ParseKey(raw);
}

} // namespace add
