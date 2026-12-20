#pragma once

#include "update_client.h"

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>

namespace pal4::inject::launcher {

struct TransferCancelled final : std::runtime_error {
    TransferCancelled() : std::runtime_error("已取消安装。") {}
};

struct TransferSkipped final : std::runtime_error {
    TransferSkipped() : std::runtime_error("已跳过此 MOD。") {}
};

// Wraps the update transport so the launcher can pause, resume, skip the
// current MOD or cancel a running install. Pausing closes the active request;
// resuming issues a new one and the HTTP transport continues from the bytes
// already saved on disk. Worker threads stop only at Checkpoint() calls and
// receive TransferCancelled / TransferSkipped from there.
class TransferControl final : public update::Transport {
public:
    TransferControl();
    explicit TransferControl(std::unique_ptr<update::Transport> inner);
    ~TransferControl() override;

    TransferControl(const TransferControl&) = delete;
    TransferControl& operator=(const TransferControl&) = delete;

    // UI thread. Cancel() also satisfies update::Transport::Cancel().
    void Pause();
    void Resume();
    void Skip();
    void Cancel() override;
    bool Paused() const;
    bool Cancelling() const;

    // Worker thread: returns while running, blocks while paused, and throws
    // TransferCancelled or (once) TransferSkipped when the work must stop.
    void Checkpoint();

    // update::Transport, driven by Store on the worker thread.
    bool Cancelled() const override;
    void Reset() override;
    std::string Get(const std::string& url) override;
    void Download(const std::string& url, const std::filesystem::path& path, std::uint64_t size,
                  const std::function<void(std::uint64_t)>& progress) override;

private:
    std::unique_ptr<update::Transport> inner_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    bool paused_ = false;
    bool skip_ = false;
    bool cancelled_ = false;
};

}  // namespace pal4::inject::launcher
