#include "AutomationRunLog.hpp"

#include <algorithm>
#include <limits>

namespace automation {
namespace {
void increment(std::size_t& count) noexcept {
    if (count != std::numeric_limits<std::size_t>::max()) ++count;
}
}

RunLog::RunLog() : bytes_(std::make_unique<std::array<char, maxBytes>>()) {}

void RunLog::Clear() noexcept {
    begin_ = size_ = evicted_ = truncated_ = 0;
}

void RunLog::Append(std::string_view message) noexcept {
    constexpr std::string_view suffix = " [truncated]";
    const bool truncated = message.size() >= maxRecordBytes;
    const auto textBytes = truncated ? maxRecordBytes - suffix.size() - 1 : message.size();
    const auto recordBytes = textBytes + (truncated ? suffix.size() : 0) + 1;
    while (recordBytes > maxBytes - size_) {
        char ch;
        do {
            ch = (*bytes_)[begin_];
            begin_ = (begin_ + 1) % maxBytes;
            --size_;
        } while (ch != '\n');
        increment(evicted_);
    }
    auto put = [this](char ch) {
        (*bytes_)[(begin_ + size_) % maxBytes] = ch;
        ++size_;
    };
    for (std::size_t i = 0; i < textBytes; ++i) {
        const auto ch = static_cast<unsigned char>(message[i]);
        put(ch >= 0x20 && ch <= 0x7e ? static_cast<char>(ch) : '?');
    }
    if (truncated) {
        for (const char ch : suffix) put(ch);
        increment(truncated_);
    }
    put('\n');
}

std::string RunLog::Snapshot() const {
    std::string result;
    result.reserve(size_);
    const auto first = std::min(size_, maxBytes - begin_);
    result.append(bytes_->data() + begin_, first);
    result.append(bytes_->data(), size_ - first);
    return result;
}

} // namespace automation
