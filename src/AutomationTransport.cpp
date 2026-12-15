#include "AutomationTransport.hpp"

#include <algorithm>
#include <stdexcept>
#include <string_view>

namespace automation {

FrameDecoder::FrameDecoder(std::size_t frameLimit, std::size_t queueLimit)
    : frameLimit_(frameLimit), queueLimit_(queueLimit) {
    if (frameLimit == 0 || frameLimit > maxFrameBytes ||
        queueLimit == 0 || queueLimit > maxQueuedFrames) {
        throw std::invalid_argument("Invalid automation decoder limits.");
    }
}

void FrameDecoder::Feed(std::span<const std::byte> bytes) {
    while (!bytes.empty()) {
        if (headerBytes_ < 4) {
            const auto count = std::min(bytes.size(), 4 - headerBytes_);
            std::copy_n(bytes.begin(), count, header_ + headerBytes_);
            headerBytes_ += count;
            bytes = bytes.subspan(count);
            if (headerBytes_ != 4) continue;
            expectedBytes_ = 0;
            for (const auto byte : header_) {
                expectedBytes_ = (expectedBytes_ << 8) | std::to_integer<unsigned>(byte);
            }
            if (expectedBytes_ == 0 || expectedBytes_ > frameLimit_) {
                throw std::invalid_argument("Invalid automation frame length.");
            }
            if (frames_.size() >= queueLimit_ ||
                expectedBytes_ > maxFrameBytes - queuedBytes_) {
                throw std::length_error("Automation incoming frame queue limit exceeded.");
            }
            payload_.clear();
            payload_.reserve(expectedBytes_);
        }
        const auto count = std::min(bytes.size(), expectedBytes_ - payload_.size());
        payload_.append(reinterpret_cast<const char*>(bytes.data()), count);
        bytes = bytes.subspan(count);
        if (payload_.size() == expectedBytes_) {
            queuedBytes_ += payload_.size();
            frames_.push_back(std::move(payload_));
            payload_.clear();
            expectedBytes_ = 0;
            headerBytes_ = 0;
        }
    }
}

std::optional<std::string> FrameDecoder::Pop() {
    if (frames_.empty()) return std::nullopt;
    auto result = std::move(frames_.front());
    frames_.pop_front();
    queuedBytes_ -= result.size();
    return result;
}

void FrameDecoder::EndOfStream() const {
    if (headerBytes_ != 0) {
        throw std::runtime_error("Automation connection closed during a frame.");
    }
}

std::vector<std::byte> EncodeFrame(std::string_view payload) {
    if (payload.empty() || payload.size() > maxFrameBytes) {
        throw std::invalid_argument("Invalid automation frame length.");
    }
    std::vector<std::byte> result(payload.size() + 4);
    const auto length = static_cast<std::uint32_t>(payload.size());
    for (unsigned i = 0; i < 4; ++i) {
        result[i] = static_cast<std::byte>((length >> (24 - 8 * i)) & 0xff);
    }
    std::copy(payload.begin(), payload.end(), reinterpret_cast<char*>(result.data() + 4));
    return result;
}

} // namespace automation
