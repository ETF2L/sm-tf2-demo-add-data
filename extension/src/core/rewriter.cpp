// Copyright 2026 ETF2L Contributors, Dave

#include "core/rewriter.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <utility>

namespace add {

namespace {

std::string TempPath(const std::string &path)
{
	return path + ".rewrite.tmp";
}

RewriteReport Failed(std::string path, std::string error)
{
	return RewriteReport{std::move(path), RewriteReport::Failed{std::move(error)}};
}

RewriteReport Dropped(std::string path, std::string reason)
{
	return RewriteReport{std::move(path), RewriteReport::Dropped{std::move(reason)}};
}

} // namespace

void Rewriter::Start(Reporter reporter)
{
	reporter_ = std::move(reporter);
	stopping_ = false;
	worker_ = std::thread(&Rewriter::Work, this);
}

std::vector<RewriteReport> Rewriter::Stop()
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		stopping_ = true;
	}
	wake_.notify_all();
	if (worker_.joinable())
		worker_.join();

	std::vector<RewriteReport> undelivered;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		undelivered.swap(finished_);
		for (const Job &job : jobs_)
			undelivered.push_back(Failed(job.rewrite.path, kUnloadedReason));
		jobs_.clear();
	}
	for (const Job &job : waiting_)
		undelivered.push_back(Failed(job.rewrite.path, kUnloadedReason));
	waiting_.clear();
	pending_.clear();
	return undelivered;
}

void Rewriter::Queue(DemoRewrite rewrite, std::string absolutePath)
{
	++pending_[rewrite.path];
	waiting_.push_back(Job{std::move(rewrite), std::move(absolutePath)});
}

void Rewriter::Drop(const std::string &path, const std::string &reason)
{
	++pending_[path];
	std::lock_guard<std::mutex> lock(mutex_);
	finished_.push_back(Dropped(path, reason));
}

void Rewriter::Cancel(const std::string &path)
{
	if (!IsPending(path))
		return;
	auto isOfPath = [&path](const Job &job) { return job.rewrite.path == path; };
	auto dropped = std::count_if(waiting_.begin(), waiting_.end(), isOfPath);
	waiting_.erase(std::remove_if(waiting_.begin(), waiting_.end(), isOfPath), waiting_.end());

	std::lock_guard<std::mutex> lock(mutex_);
	dropped += std::count_if(jobs_.begin(), jobs_.end(), isOfPath);
	jobs_.erase(std::remove_if(jobs_.begin(), jobs_.end(), isOfPath), jobs_.end());
	if (running_ && !isRunningDropped_ && isOfPath(*running_)) {
		isRunningDropped_ = true;
		++dropped;
	}
	for (; dropped > 0; --dropped)
		finished_.push_back(Dropped(path, kFileReusedReason));
}

void Rewriter::OnGameFrame()
{
	if (!waiting_.empty()) {
		{
			std::lock_guard<std::mutex> lock(mutex_);
			for (Job &job : waiting_)
				jobs_.push_back(std::move(job));
		}
		waiting_.clear();
		wake_.notify_one();
	}

	std::vector<RewriteReport> reports;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		reports.swap(finished_);
	}
	for (const RewriteReport &report : reports) {
		auto pending = pending_.find(report.path);
		if (pending != pending_.end() && --pending->second == 0)
			pending_.erase(pending);
		reporter_(report);
	}
}

void Rewriter::Work()
{
	for (;;) {
		Job job;
		{
			std::unique_lock<std::mutex> lock(mutex_);
			wake_.wait(lock, [this]() { return stopping_ || !jobs_.empty(); });
			if (stopping_)
				return;
			job = std::move(jobs_.front());
			jobs_.pop_front();
			running_ = &job;
			isRunningDropped_ = false;
		}
		try {
			Finish(job, Prepare(job));
		} catch (...) {
			/* Prepare turns every failure of the rewrite into its report;
			 * only the small allocations of the bookkeeping can fail here,
			 * once the demo's memory is freed. The job's report is lost,
			 * but the worker goes on. */
			std::lock_guard<std::mutex> lock(mutex_);
			running_ = nullptr;
		}
	}
}

Rewriter::Prepared Rewriter::Prepare(const Job &job)
{
	Prepared prepared = TryRewriteIntoTemp(job);
	if (std::holds_alternative<RewriteReport::Failed>(prepared))
		files_.Remove(TempPath(job.absolutePath));
	return prepared;
}

Rewriter::Prepared Rewriter::TryRewriteIntoTemp(const Job &job)
{
	try {
		return RewriteIntoTemp(job);
	} catch (const std::exception &failure) {
		return RewriteReport::Failed{std::string("the rewrite failed: ") + failure.what()};
	} catch (...) {
		return RewriteReport::Failed{"the rewrite failed: an unknown error"};
	}
}

Rewriter::Prepared Rewriter::RewriteIntoTemp(const Job &job)
{
	FileContents demo = files_.Read(job.absolutePath);
	if (!demo.Succeeded())
		return RewriteReport::Failed{std::move(demo.error)};
	RewriteResult result = RewriteDemo(demo.bytes, job.rewrite);
	std::vector<uint8_t>().swap(demo.bytes); /* the demo is in memory once less while the result is written */
	if (!result.Succeeded())
		return RewriteReport::Failed{std::move(result.error)};
	std::string error = files_.WriteSynced(TempPath(job.absolutePath), result.demo, demo.mode);
	if (!error.empty())
		return RewriteReport::Failed{std::move(error)};
	return Written{std::move(result.splice)};
}

void Rewriter::Finish(const Job &job, Prepared prepared)
{
	RewriteReport report{job.rewrite.path, RewriteReport::Failed{}};
	{
		std::lock_guard<std::mutex> lock(mutex_);
		bool isDropped = isRunningDropped_;
		running_ = nullptr;
		if (isDropped) {
			/* Cancel reported it; a new recording owns the file now. */
			if (std::holds_alternative<Written>(prepared))
				files_.Remove(TempPath(job.absolutePath));
			return;
		}
		report.outcome = Rename(job, std::move(prepared));
	}
	if (auto *rewritten = std::get_if<RewriteReport::Rewritten>(&report.outcome))
		rewritten->syncError = files_.SyncDirectory(job.absolutePath);
	std::lock_guard<std::mutex> lock(mutex_);
	finished_.push_back(std::move(report));
}

RewriteReport::Outcome Rewriter::Rename(const Job &job, Prepared prepared)
{
	if (auto *failed = std::get_if<RewriteReport::Failed>(&prepared))
		return std::move(*failed);
	std::string temp = TempPath(job.absolutePath);
	std::string error = files_.Replace(temp, job.absolutePath);
	if (!error.empty()) {
		files_.Remove(temp);
		return RewriteReport::Failed{std::move(error)};
	}
	return RewriteReport::Rewritten{std::move(std::get<Written>(prepared).splice), ""};
}

} // namespace add
