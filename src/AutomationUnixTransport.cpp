#include "AutomationTransport.hpp"
#include "AutomationHandshake.hpp"
#include "AutomationOwnership.hpp"

#include <fcntl.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <system_error>

namespace automation {
namespace {

[[noreturn]] void fail(const char* operation) {
    throw std::system_error(errno, std::generic_category(), operation);
}

class UnixStream final : public ByteStream {
public:
    explicit UnixStream(int fd) : fd_(fd) {}
    ~UnixStream() override { close(fd_); }

    IoResult Read(std::span<std::byte> destination) override {
        if (destination.empty()) throw std::invalid_argument("Read buffer must not be empty.");
        for (;;) {
            const auto count = recv(fd_, destination.data(), destination.size(), 0);
            if (count > 0) return {IoStatus::Progress, static_cast<std::size_t>(count)};
            if (count == 0) return {IoStatus::Closed, 0};
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) return {IoStatus::WouldBlock, 0};
            fail("Reading automation socket");
        }
    }

    IoResult Write(std::span<const std::byte> source) override {
        if (source.empty()) throw std::invalid_argument("Write buffer must not be empty.");
        for (;;) {
            const auto count = send(fd_, source.data(), source.size(), MSG_NOSIGNAL);
            if (count > 0) return {IoStatus::Progress, static_cast<std::size_t>(count)};
            if (count == 0) return {IoStatus::Closed, 0};
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) return {IoStatus::WouldBlock, 0};
            if (errno == EPIPE || errno == ECONNRESET) return {IoStatus::Closed, 0};
            fail("Writing automation socket");
        }
    }

private:
    int fd_;
};

class UnixListener final : public Listener {
public:
    UnixListener() {
        char directory[] = "/tmp/oswald-automation-XXXXXX";
        const char* created = mkdtemp(directory);
        if (!created) fail("Creating automation directory");
        directory_ = created;
        path_ = directory_ + "/socket";
        try {
            fd_ = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
            if (fd_ < 0) fail("Creating automation socket");
            sockaddr_un address{};
            address.sun_family = AF_UNIX;
            if (path_.size() >= sizeof(address.sun_path)) {
                throw std::length_error("Automation socket path is too long.");
            }
            std::memcpy(address.sun_path, path_.c_str(), path_.size() + 1);
            if (bind(fd_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0) {
                fail("Binding automation socket");
            }
            bound_ = true;
            if (chmod(path_.c_str(), 0600) < 0) fail("Securing automation socket");
            if (listen(fd_, 8) < 0) fail("Listening on automation socket");
        } catch (...) {
            cleanup();
            throw;
        }
    }

    ~UnixListener() override { cleanup(); }

    std::unique_ptr<ByteStream> Accept() override {
        int peer;
        for (;;) {
            peer = accept4(fd_, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
            if (peer >= 0) break;
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) return {};
            fail("Accepting automation connection");
        }
        ucred credentials{};
        socklen_t size = sizeof(credentials);
        if (getsockopt(peer, SOL_SOCKET, SO_PEERCRED, &credentials, &size) < 0) {
            const int error = errno;
            close(peer);
            throw std::system_error(error, std::generic_category(), "Checking automation peer");
        }
        if (size != sizeof(credentials) || credentials.uid != geteuid()) {
            close(peer);
            throw std::runtime_error("Automation peer has an unauthorized user ID.");
        }
        try {
            return std::make_unique<UnixStream>(peer);
        } catch (...) {
            close(peer);
            throw;
        }
    }

    std::string Endpoint() const override { return path_; }

private:
    void cleanup() noexcept {
        if (fd_ >= 0) close(fd_);
        fd_ = -1;
        if (bound_) unlink(path_.c_str());
        bound_ = false;
        if (!directory_.empty()) rmdir(directory_.c_str());
    }

    int fd_ = -1;
    bool bound_ = false;
    std::string directory_;
    std::string path_;
};

} // namespace

std::unique_ptr<Listener> CreatePrivateUnixListener() {
    return std::make_unique<UnixListener>();
}

Credential GenerateCredential() {
    Credential credential{};
    std::size_t offset = 0;
    while (offset < credential.size()) {
        const auto count = getrandom(credential.data() + offset, credential.size() - offset, 0);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            if (count == 0) throw std::runtime_error("Random source returned no credential data.");
            fail("Generating automation credential");
        }
        offset += static_cast<std::size_t>(count);
    }
    return credential;
}

namespace {

bool validConnectionInfo(const ConnectionInfo& info) {
    return !info.endpoint.empty() && info.endpoint.front() == '/' &&
           info.endpoint.size() < sizeof(sockaddr_un::sun_path) &&
           std::all_of(info.endpoint.begin(), info.endpoint.end(), [](unsigned char ch) {
               return ch >= 0x21 && ch <= 0x7e;
           }) &&
           !info.client.empty() && info.client.size() <= 128 &&
           std::all_of(info.client.begin(), info.client.end(), [](unsigned char ch) {
               return ch >= 0x21 && ch <= 0x7e;
           });
}

void readExact(int fd, std::span<std::byte> destination) {
    while (!destination.empty()) {
        const auto count = read(fd, destination.data(), destination.size());
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) fail("Reading automation provisioning pipe");
        if (count == 0) throw std::runtime_error("Truncated automation provisioning pipe.");
        destination = destination.subspan(static_cast<std::size_t>(count));
    }
}

} // namespace

CredentialPipe::CredentialPipe(const ConnectionInfo& info) {
    if (!validConnectionInfo(info)) throw std::invalid_argument("Invalid automation connection info.");
    std::vector<std::byte> payload;
    payload.reserve(8 + info.endpoint.size() + info.client.size() + info.credential.size());
    for (const char ch : std::string_view("OSW1")) payload.push_back(static_cast<std::byte>(ch));
    payload.push_back(static_cast<std::byte>(info.endpoint.size() >> 8));
    payload.push_back(static_cast<std::byte>(info.endpoint.size() & 0xff));
    payload.push_back(static_cast<std::byte>(info.client.size() >> 8));
    payload.push_back(static_cast<std::byte>(info.client.size() & 0xff));
    for (const char ch : info.endpoint) payload.push_back(static_cast<std::byte>(ch));
    for (const char ch : info.client) payload.push_back(static_cast<std::byte>(ch));
    payload.insert(payload.end(), info.credential.begin(), info.credential.end());
    int descriptors[2];
    if (pipe2(descriptors, O_CLOEXEC) < 0) fail("Creating automation credential pipe");
    fd_ = descriptors[0];
    std::size_t offset = 0;
    while (offset < payload.size()) {
        const auto count = write(descriptors[1], payload.data() + offset, payload.size() - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            const int error = count == 0 ? EIO : errno;
            close(descriptors[1]);
            close(fd_);
            fd_ = -1;
            throw std::system_error(error, std::generic_category(),
                                    "Writing automation credential pipe");
        }
        offset += static_cast<std::size_t>(count);
    }
    close(descriptors[1]);
}

ConnectionInfo ReadConnectionInfo(int fd) {
    std::array<std::byte, 8> header{};
    readExact(fd, header);
    if (header[0] != std::byte{'O'} || header[1] != std::byte{'S'} ||
        header[2] != std::byte{'W'} || header[3] != std::byte{'1'}) {
        throw std::runtime_error("Invalid automation provisioning header.");
    }
    const auto length = [&](std::size_t index) {
        return (std::to_integer<std::size_t>(header[index]) << 8) |
               std::to_integer<std::size_t>(header[index + 1]);
    };
    const auto endpointLength = length(4);
    const auto clientLength = length(6);
    if (endpointLength == 0 || endpointLength >= sizeof(sockaddr_un::sun_path) ||
        clientLength == 0 || clientLength > 128) {
        throw std::runtime_error("Invalid automation provisioning lengths.");
    }
    std::vector<std::byte> payload(endpointLength + clientLength + Credential{}.size());
    readExact(fd, payload);
    std::byte extra{};
    ssize_t trailing;
    do { trailing = read(fd, &extra, 1); } while (trailing < 0 && errno == EINTR);
    if (trailing < 0) fail("Reading automation provisioning pipe");
    if (trailing != 0) throw std::runtime_error("Unexpected automation provisioning data.");
    ConnectionInfo info;
    info.endpoint.assign(reinterpret_cast<const char*>(payload.data()), endpointLength);
    info.client.assign(reinterpret_cast<const char*>(payload.data() + endpointLength), clientLength);
    std::copy_n(payload.begin() + endpointLength + clientLength, info.credential.size(),
                info.credential.begin());
    if (!validConnectionInfo(info)) throw std::runtime_error("Invalid automation provisioning data.");
    return info;
}

CredentialPipe::~CredentialPipe() {
    if (fd_ >= 0) close(fd_);
}

CredentialPipe::CredentialPipe(CredentialPipe&& other) noexcept : fd_(other.Release()) {}

CredentialPipe& CredentialPipe::operator=(CredentialPipe&& other) noexcept {
    if (this != &other) {
        if (fd_ >= 0) close(fd_);
        fd_ = other.Release();
    }
    return *this;
}

int CredentialPipe::Release() noexcept {
    const int fd = fd_;
    fd_ = -1;
    return fd;
}

} // namespace automation
