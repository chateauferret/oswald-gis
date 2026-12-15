#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace automation {

inline constexpr std::size_t maxFrameBytes = 1024 * 1024;
inline constexpr std::size_t maxQueuedFrames = 64;

class FrameDecoder {
public:
    explicit FrameDecoder(std::size_t frameLimit = maxFrameBytes,
                          std::size_t queueLimit = maxQueuedFrames);
    void Feed(std::span<const std::byte> bytes);
    std::optional<std::string> Pop();
    void EndOfStream() const;
    bool HasPartialFrame() const { return headerBytes_ != 0; }
    std::size_t QueuedFrames() const { return frames_.size(); }

private:
    std::size_t frameLimit_;
    std::size_t queueLimit_;
    std::byte header_[4]{};
    std::size_t headerBytes_ = 0;
    std::size_t expectedBytes_ = 0;
    std::string payload_;
    std::size_t queuedBytes_ = 0;
    std::deque<std::string> frames_;
};

std::vector<std::byte> EncodeFrame(std::string_view payload);

enum class IoStatus { Progress, WouldBlock, Closed };

struct IoResult {
    IoStatus status;
    std::size_t bytes;
};

class ByteStream {
public:
    virtual ~ByteStream() = default;
    virtual IoResult Read(std::span<std::byte> destination) = 0;
    virtual IoResult Write(std::span<const std::byte> source) = 0;
};

class Listener {
public:
    virtual ~Listener() = default;
    virtual std::unique_ptr<ByteStream> Accept() = 0;
    virtual std::string Endpoint() const = 0;
};

// Creates a private Linux endpoint. Same-user peer credentials are checked on accept;
// callers must also authenticate and authorize protocol sessions before use.
std::unique_ptr<Listener> CreatePrivateUnixListener();

} // namespace automation
