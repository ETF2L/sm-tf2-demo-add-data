// Copyright 2026 ETF2L Contributors, Dave
//
// Table names and keys as a demo holds them. The game client compares string
// table names and keys without regard to the case of ASCII letters, and
// tf-demo-parser refuses a whole demo with a name or key that is not UTF-8,
// so every name and key is parsed here before the extension uses it.

#ifndef DEMO_ADD_DATA_CORE_NAMES_H
#define DEMO_ADD_DATA_CORE_NAMES_H

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace add {

/* The client reads table names into a buffer of 256 bytes; keys, which it
 * reads into 1024 bytes, share the limit. */
constexpr size_t kMaxNameBytes = 255;

enum class NameError {
	None,
	Empty,
	TooLong,
	NotUtf8,
	/* The demo ends a name at its first zero byte. */
	ContainsZero,
	/* The engine reads a leading colon of a table name as the mark of a file
	 * name table. */
	LeadingColon,
};

/* What is wrong with a name, for an error message. */
const char *DescribeNameError(NameError error);

/* A table name or key that the demo can hold: 1 to kMaxNameBytes bytes of
 * UTF-8 without a zero byte, ASCII letters in lower case. */
class DemoName {
public:
	struct Parsed;

	/* A key: folded to lower case, or what is wrong with it. */
	static Parsed ParseKey(std::string_view raw);
	/* A table name: as a key, and not starting with a colon. */
	static Parsed ParseTableName(std::string_view raw);

	const std::string &Text() const { return text_; }
	bool operator<(const DemoName &other) const { return text_ < other.text_; }
	bool operator==(const DemoName &other) const { return text_ == other.text_; }

private:
	explicit DemoName(std::string text) : text_(std::move(text)) {}

	std::string text_;
};

struct DemoName::Parsed {
	std::optional<DemoName> name;
	NameError error = NameError::None;
};

/* True when the bytes are well-formed UTF-8 (no overlong forms, surrogates or
 * code points beyond U+10FFFF), as Rust's String::from_utf8 wants them. */
bool IsUtf8(std::string_view bytes);

} // namespace add

#endif // DEMO_ADD_DATA_CORE_NAMES_H
