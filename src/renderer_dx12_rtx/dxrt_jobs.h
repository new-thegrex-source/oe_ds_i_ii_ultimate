#pragma once

#include <algorithm>
#include <atomic>
#include <system_error>
#include <thread>
#include <vector>

// Jobs must operate on independent data and must not call the engine API.
static unsigned DXRT_JobThreads()
{
	const int limit = ri.Cvar_Get("r_dxrtThreads", "0", CVAR_ARCHIVE)->integer;
	DWORD_PTR processMask = 0, systemMask = 0;
	unsigned available = 0;
	if (GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask)) {
		for (; processMask; processMask &= processMask - 1)
			++available;
	}
	if (!available)
		available = (std::max)(1u, std::thread::hardware_concurrency());
	return limit > 0 ? (std::min)(available, static_cast<unsigned>(limit)) : available;
}

template<class Job>
static void DXRT_ParallelFor(unsigned count, Job job)
{
	if (!count) return;
	const unsigned threads = (std::min)(count, DXRT_JobThreads());
	if (threads == 1) {
		for (unsigned i = 0; i < count; ++i) job(i);
		return;
	}
	std::atomic<unsigned> next{0};
	auto run = [&] {
		for (;;) {
			const unsigned i = next.fetch_add(1, std::memory_order_relaxed);
			if (i >= count) return;
			job(i);
		}
	};
	std::vector<std::thread> workers;
	workers.reserve(threads - 1);
	for (unsigned i = 1; i < threads; ++i) {
		try {
			workers.emplace_back(run);
		} catch (const std::system_error&) {
			break;
		}
	}
	run();
	for (auto& worker : workers) worker.join();
}
