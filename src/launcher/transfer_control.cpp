#include "transfer_control.h"

#include <utility>

namespace pal4::inject::launcher {

TransferControl::TransferControl() : TransferControl(update::MakeHttpTransport()) {}

TransferControl::TransferControl(std::unique_ptr<update::Transport> inner) : inner_(std::move(inner)) {
    if (!inner_) inner_ = update::MakeHttpTransport();
}

TransferControl::~TransferControl() = default;

void TransferControl::Pause() {
    std::scoped_lock lock(mutex_);
    if (cancelled_ || skip_ || paused_) return;
    paused_ = true;
    // Closing the active request makes the blocked WinHTTP read return, so the
    // worker reaches Checkpoint() and parks until Resume().
    inner_->Cancel();
}

void TransferControl::Resume() {
    std::scoped_lock lock(mutex_);
    if (!paused_) return;
    paused_ = false;
    cv_.notify_all();
}

void TransferControl::Skip() {
    std::scoped_lock lock(mutex_);
    if (cancelled_) return;
    skip_ = true;
    paused_ = false;
    inner_->Cancel();
    cv_.notify_all();
}

void TransferControl::Cancel() {
    std::scoped_lock lock(mutex_);
    if (cancelled_) return;
    cancelled_ = true;
    paused_ = false;
    inner_->Cancel();
    cv_.notify_all();
}

bool TransferControl::Paused() const {
    std::scoped_lock lock(mutex_);
    return paused_;
}

bool TransferControl::Cancelling() const {
    std::scoped_lock lock(mutex_);
    return cancelled_;
}

bool TransferControl::Cancelled() const {
    std::scoped_lock lock(mutex_);
    return cancelled_ || skip_;
}

void TransferControl::Reset() {
    std::scoped_lock lock(mutex_);
    inner_->Reset();
}

void TransferControl::Checkpoint() {
    std::unique_lock lock(mutex_);
    for (;;) {
        if (cancelled_) throw TransferCancelled{};
        if (skip_) {
            skip_ = false;
            throw TransferSkipped{};
        }
        if (!paused_) return;
        cv_.wait(lock);
    }
}

std::string TransferControl::Get(const std::string& url) {
    for (;;) {
        Checkpoint();
        {
            std::scoped_lock lock(mutex_);
            inner_->Reset();
        }
        try {
            return inner_->Get(url);
        } catch (const std::exception&) {
            std::scoped_lock lock(mutex_);
            if (!paused_ && !skip_ && !cancelled_) throw;
        }
    }
}

void TransferControl::Download(const std::string& url, const std::filesystem::path& path,
                               std::uint64_t size, const std::function<void(std::uint64_t)>& progress) {
    for (;;) {
        Checkpoint();
        {
            std::scoped_lock lock(mutex_);
            inner_->Reset();
        }
        try {
            inner_->Download(url, path, size, progress);
            break;
        } catch (const std::exception&) {
            std::scoped_lock lock(mutex_);
            if (!paused_ && !skip_ && !cancelled_) throw;
        }
    }
    // A pause or cancel that arrives right after the last byte must still be
    // honored before verification and promotion start.
    Checkpoint();
}

}  // namespace pal4::inject::launcher
