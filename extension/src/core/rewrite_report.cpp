// Copyright 2026 ETF2L Contributors, Dave

#include "core/rewrite_report.h"

namespace add {

namespace {

LogLine DescribeSplice(const std::string &path, const SpliceReport &splice)
{
	if (!splice.error.empty())
		return LogLine{LogSeverity::Error,
		               "The poses are not in the demo " + path + " (its events are): " + splice.error};
	return LogLine{LogSeverity::Message,
	               "The demo " + path + " has its poses: " + std::to_string(splice.posesSpliced) + " put in, " +
	                   std::to_string(splice.posesSkipped) + " on ticks without entity frames, " +
	                   std::to_string(splice.posesUnplaceable) + " of entities missing at their tick, " +
	                   std::to_string(splice.handbacks) + " hand-backs"};
}

} // namespace

std::vector<LogLine> DescribeRewrite(const RewriteReport &report)
{
	const std::string &path = report.path;
	if (const auto *dropped = std::get_if<RewriteReport::Dropped>(&report.outcome))
		return {LogLine{LogSeverity::Error,
		                "The demo " + path + " is not rewritten, its events and poses are lost: " + dropped->reason}};
	if (const auto *failed = std::get_if<RewriteReport::Failed>(&report.outcome))
		return {LogLine{LogSeverity::Error,
		                "The demo " + path + " stays as it was, its events and poses are not in it: " + failed->error}};

	const auto &rewritten = std::get<RewriteReport::Rewritten>(report.outcome);
	std::vector<LogLine> lines;
	if (!rewritten.syncError.empty())
		lines.push_back(LogLine{LogSeverity::Error, "The demo " + path +
		                                                " is rewritten, but the rewrite may not survive a crash: " +
		                                                rewritten.syncError});
	if (rewritten.splice)
		lines.push_back(DescribeSplice(path, *rewritten.splice));
	return lines;
}

std::vector<LogLine> DescribeUnreportedRewrite(const RewriteReport &report)
{
	std::vector<LogLine> lines = DescribeRewrite(report);
	if (report.Succeeded())
		lines.insert(lines.begin(),
		             LogLine{LogSeverity::Message, "The demo " + report.path +
		                                               " is rewritten, but not reported to plugins: the extension "
		                                               "unloaded"});
	return lines;
}

} // namespace add
