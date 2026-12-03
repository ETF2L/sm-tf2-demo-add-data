// Copyright 2026 ETF2L Contributors, Dave
//
// What became of the rewrite of a stopped demo, and the log lines that tell
// it: the demo was rewritten, or the rewrite failed and the demo stays as it
// was, or the rewrite was dropped before it replaced the demo.

#ifndef DEMO_ADD_DATA_CORE_REWRITE_REPORT_H
#define DEMO_ADD_DATA_CORE_REWRITE_REPORT_H

#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "core/rewrite.h"

namespace add {

struct RewriteReport {
	/* The events are in the demo. splice tells what became of the poses,
	 * when there were any; syncError why the replaced demo may not survive a
	 * crash, empty when it will. */
	struct Rewritten {
		std::optional<SpliceReport> splice;
		std::string syncError;
	};
	/* The demo stays as it was, for the reason given. */
	struct Failed {
		std::string error;
	};
	/* The rewrite was dropped before it replaced the demo, for the reason
	 * given; the demo is not rewritten. */
	struct Dropped {
		std::string reason;
	};

	using Outcome = std::variant<Rewritten, Failed, Dropped>;

	/* The name plugins know the demo by. */
	std::string path;
	Outcome outcome;

	bool Succeeded() const { return std::holds_alternative<Rewritten>(outcome); }
};

enum class LogSeverity {
	Error,
	Message,
};

struct LogLine {
	LogSeverity severity;
	std::string text;
};

/* The lines the extension logs for the report, in order: one for a failed
 * or dropped rewrite; for a rewritten demo one when it may not survive a
 * crash and one on its poses, when there were any. */
std::vector<LogLine> DescribeRewrite(const RewriteReport &report);

/* The lines for a report the extension cannot deliver to plugins, since it
 * unloads: those of DescribeRewrite, after one that tells so for a
 * rewritten demo. */
std::vector<LogLine> DescribeUnreportedRewrite(const RewriteReport &report);

} // namespace add

#endif // DEMO_ADD_DATA_CORE_REWRITE_REPORT_H
