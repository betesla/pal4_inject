#pragma once

#include <atomic>
#include <cstddef>
#include <future>
#include <vector>

namespace pal4::mods {

// Workers share fn; callers own synchronization (e.g. one output slot per
// index). Wait for all workers before returning or propagating an exception.
template <typename Function>
void ForEachIndex(std::size_t count, Function&& fn) {
    std::atomic<std::size_t> next{0};
    const auto run = [&] {
        for (;;) {
            const auto index = next.fetch_add(1, std::memory_order_relaxed);
            if (index >= count) return;
            fn(index);
        }
    };
    std::vector<std::future<void>> workers;
    for (std::size_t i = 1; i < count && i < 4; ++i) {
        workers.push_back(std::async(std::launch::async, run));
    }
    run();
    for (auto& worker : workers) worker.get();
}

}  // namespace pal4::mods
