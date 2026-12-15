#pragma once

#include <cstddef>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace automation {

// Checked accumulation of native buffer sizes before attempting a reservation.
class MemoryEstimate {
public:
    void Add(std::size_t count, std::size_t elementBytes) {
        if (elementBytes != 0 && count > std::numeric_limits<std::size_t>::max() / elementBytes) {
            throw std::length_error("Automation memory estimate overflow.");
        }
        const auto bytes = count * elementBytes;
        if (bytes > std::numeric_limits<std::size_t>::max() - bytes_) {
            throw std::length_error("Automation memory estimate overflow.");
        }
        bytes_ += bytes;
    }

    std::size_t Bytes() const { return bytes_; }

private:
    std::size_t bytes_ = 0;
};

class MemoryBudget {
    struct State {
        explicit State(std::size_t maximum) : limit(maximum) {}
        std::mutex mutex;
        const std::size_t limit;
        std::size_t reserved = 0;
    };

public:
    class Reservation {
    public:
        Reservation(const Reservation&) = delete;
        Reservation& operator=(const Reservation&) = delete;
        Reservation(Reservation&& other) noexcept
            : state_(std::move(other.state_)), bytes_(std::exchange(other.bytes_, 0)) {}
        Reservation& operator=(Reservation&& other) noexcept {
            if (this != &other) {
                Release();
                state_ = std::move(other.state_);
                bytes_ = std::exchange(other.bytes_, 0);
            }
            return *this;
        }
        ~Reservation() { Release(); }
        std::size_t Bytes() const { return bytes_; }
        void GrowTo(std::size_t bytes) {
            if (!state_ || bytes < bytes_) {
                throw std::invalid_argument("Invalid automation reservation growth.");
            }
            std::lock_guard lock(state_->mutex);
            const auto extra = bytes - bytes_;
            if (extra > state_->limit - state_->reserved) {
                throw std::length_error("Automation memory budget exceeded.");
            }
            state_->reserved += extra;
            bytes_ = bytes;
        }

        void Release() noexcept {
            if (!state_) return;
            {
                std::lock_guard lock(state_->mutex);
                state_->reserved -= bytes_;
            }
            state_.reset();
            bytes_ = 0;
        }

    private:
        friend class MemoryBudget;
        Reservation(std::shared_ptr<State> state, std::size_t bytes)
            : state_(std::move(state)), bytes_(bytes) {}
        std::shared_ptr<State> state_;
        std::size_t bytes_ = 0;
    };

    explicit MemoryBudget(std::size_t limit) : state_(std::make_shared<State>(limit)) {}
    MemoryBudget(const MemoryBudget&) = delete;
    MemoryBudget& operator=(const MemoryBudget&) = delete;

    Reservation Reserve(std::size_t bytes) {
        std::lock_guard lock(state_->mutex);
        if (bytes > state_->limit - state_->reserved) {
            throw std::length_error("Automation memory budget exceeded.");
        }
        state_->reserved += bytes;
        return Reservation(state_, bytes);
    }

    std::size_t Reserved() const {
        std::lock_guard lock(state_->mutex);
        return state_->reserved;
    }
    std::size_t Available() const {
        std::lock_guard lock(state_->mutex);
        return state_->limit - state_->reserved;
    }
    std::size_t Limit() const { return state_->limit; }

private:
    std::shared_ptr<State> state_;
};

} // namespace automation
