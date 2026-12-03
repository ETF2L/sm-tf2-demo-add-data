// Copyright 2026 ETF2L Contributors, Dave
//
// Rewrites stopped demos on a worker thread. A rewrite is pending from the
// stop of its recording until its result was reported. It waits for the next
// game frame, when the engine has closed the demo, and then runs on the
// worker: the demo is read whole, the poses and events are put in
// (core/rewrite.h), and the result is written to a temp file next to it,
// synced to the disk and renamed onto it. A demo that cannot be rewritten
// stays as it was; an exception on the worker fails only its rewrite. Every
// job carries its report from the start, so that it is reported even when
// the worker runs out of memory.
// Results are reported on a game frame, on the main thread. The files are
// reached through DemoFiles, so that neither SourceMod nor a file system is
// needed here.
//
// A recording that starts on a demo file drops every rewrite of that file
// that has not been reported yet. The worker checks for that and renames
// under the same lock, so a dropped rewrite never replaces the new recording;
// one that replaced the demo already is reported as dropped, since the new
// recording empties the file.

#ifndef DEMO_ADD_DATA_CORE_REWRITER_H
#define DEMO_ADD_DATA_CORE_REWRITER_H

#include <condition_variable>
#include <deque>
#include <functional>
#include <list>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include "core/demo_files.h"
#include "core/events.h"
#include "core/rewrite.h"
#include "core/rewrite_report.h"

namespace add {

/* The reason of the rewrites that were waiting or queued when the rewriter
 * stopped. */
constexpr char kUnloadedReason[] = "the extension unloaded before its rewrite";
/* The error of a rewrite that failed without a description. */
constexpr char kUnknownError[] = "the rewrite failed: an unknown error";

class Rewriter {
public:
	using Reporter = std::function<void(const RewriteReport &report)>;

	/* The files are used on the worker, as long as it runs. */
	explicit Rewriter(DemoFiles &files) : files_(files) {}

	void Start(Reporter reporter);
	/* Waits for the rewrite the worker is running. Returns the reports
	 * that were not delivered: the finished ones, and failed ones of the
	 * rewrites that will not run, whose demos stay as they were. */
	std::vector<RewriteReport> Stop();

	/* Main thread. absolutePath is the demo file on disk; rewrite.path the
	 * name plugins know it by. */
	void Queue(DemoRewrite rewrite, std::string absolutePath);
	/* Main thread: a rewrite that cannot be done, reported as dropped on the
	 * next game frame and pending until then. */
	void Drop(const std::string &path, const std::string &reason);
	/* Main thread, before a recording starts on the path: drops every
	 * rewrite of the path that has not been reported yet, waiting for a
	 * rename that is under way. */
	void Cancel(const std::string &path);
	bool IsPending(const std::string &path) const { return pending_.count(path) != 0; }

	/* Main thread, every game frame. */
	void OnGameFrame();

private:
	struct Job {
		DemoRewrite rewrite;
		std::string absolutePath;
		std::string tempPath;
		/* One report, what became of the demo so far: failed until the
		 * rename. A list, so that it is handed over without allocating. */
		std::list<RewriteReport> report;

		RewriteReport::Outcome &Outcome() { return report.front().outcome; }
	};

	/* The rewritten demo waits in the job's temp file, with what became of
	 * its poses. */
	struct Written {
		std::optional<SpliceReport> splice;
	};
	/* What the worker made of a job before its rename. */
	using Prepared = std::variant<Written, RewriteReport::Failed>;

	void Work();
	/* Rewrites the job's demo into its temp file, which is removed when
	 * that fails. */
	Prepared Prepare(const Job &job);
	Prepared TryRewriteIntoTemp(const Job &job);
	Prepared RewriteIntoTemp(const Job &job);
	/* Renames and reports the job, unless Cancel dropped it while it ran. */
	void Finish(Job &job, Prepared prepared);
	/* Under mutex_, so that Cancel waits for it: the temp file replaces
	 * the demo, or the job failed. */
	void Rename(Job &job, Prepared prepared);
	/* Hands the job's report to the main thread, unless Cancel dropped the
	 * job; allocates nothing. */
	void Report(Job &job) noexcept;

	DemoFiles &files_;
	Reporter reporter_;
	/* Main thread only: the jobs queued since the last game frame, and how
	 * many rewrites of each path are pending. */
	std::vector<Job> waiting_;
	std::map<std::string, int> pending_;

	/* Shared with the worker, under mutex_. running_ is the job the worker
	 * runs, until its rename is done or refused; isRunningDropped_ tells
	 * that a new recording on its file dropped it. */
	std::mutex mutex_;
	std::condition_variable wake_;
	std::deque<Job> jobs_;
	std::list<RewriteReport> finished_;
	const Job *running_ = nullptr;
	bool isRunningDropped_ = false;
	bool stopping_ = false;
	std::thread worker_;
};

} // namespace add

#endif // DEMO_ADD_DATA_CORE_REWRITER_H
