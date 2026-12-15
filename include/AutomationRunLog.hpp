#pragma once

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

namespace automation {

// Owner-thread diagnostic tail, independent of request/status retention.
class RunLog {
public:
    static constexpr std::size_t maxBytes = 1024 * 1024;
    static constexpr std::size_t maxRecordBytes = 512;

    RunLog();
    void Clear() noexcept;
    // Internal diagnostics only: never pass credentials or raw protocol data.
    // Single-line ASCII records; oversized messages are visibly truncated.
    void Append(std::string_view message) noexcept;
    std::string Snapshot() const;
    std::size_t Size() const { return size_; }
    std::size_t EvictedRecords() const { return evicted_; }
    std::size_t TruncatedRecords() const { return truncated_; }

private:
    std::unique_ptr<std::array<char, maxBytes>> bytes_;
    std::size_t begin_ = 0;
    std::size_t size_ = 0;
    std::size_t evicted_ = 0;
    std::size_t truncated_ = 0;
};

} // namespace automation
