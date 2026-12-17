#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>

namespace automation {

using Credential = std::array<std::byte, 32>;

// Platform adapters must obtain credentials from an operating-system CSPRNG.
Credential GenerateCredential();

enum class Permission { ReadOnly, Writer };
enum class RequestState { Queued, Preparing, Committed, Failed, Cancelled, Indeterminate };
enum class ErrorCode { Validation, Authorization, Conflict, Limit, Stale, Cancelled, Capability };

class OwnershipError : public std::runtime_error {
public:
    OwnershipError(ErrorCode code, const char* message)
        : std::runtime_error(message), code_(code) {}
    ErrorCode Code() const { return code_; }

private:
    ErrorCode code_;
};

struct DocumentVersion {
    std::string id;
    std::uint64_t revision;
    std::uint64_t meshRevision;
    bool operator==(const DocumentVersion&) const = default;
};

struct RequestStatus {
    RequestState state;
    std::string result;
};

// In-process authority for one run and one document. Different instances are
// independent; the host must arbitrate writers across runs. This does not open
// a listener, parse JSON, or make application mutations by itself.
class Ownership {
public:
    static constexpr std::size_t maxSessions = 64;
    static constexpr std::size_t maxRequests = 1024;
    static constexpr std::size_t maxRetainedBytes = 1024 * 1024;
    static constexpr std::size_t maxIdBytes = 128;
    static constexpr std::size_t maxResultBytes = 4096;
    static constexpr std::size_t maxExecutingMutations = 1;
    using Session = std::uint64_t;
    using Lease = std::uint64_t;

    Ownership(Credential credential, std::string client, Permission permission,
              std::string documentId);
    Ownership(const Ownership&) = delete;
    Ownership& operator=(const Ownership&) = delete;

    Session Authenticate(std::span<const std::byte> credential, std::string_view client,
                         unsigned protocolMajor, unsigned apiMajor);
    Permission GrantedPermission() const { return permission_; }
    void Disconnect(Session session);
    bool DisconnectIfPresent(Session session);
    // Host shutdown/replacement: revoke every session and writer lease, and
    // mark outstanding work cancelled without waiting for native cleanup.
    void DisconnectAll();
    Lease AcquireWriter(Session session, std::string_view documentId);
    void ReleaseWriter(Session session, Lease lease);
    bool IsWriterActive() const;
    void CheckWriter(Session session, Lease lease) const;

    // Reusing an ID with identical input returns the retained status; different
    // input is rejected. Accepted IDs are never evicted during the run.
    RequestStatus Submit(Session session, Lease lease, std::string id,
                         std::string canonicalRequest, DocumentVersion expected);
    std::stop_token Begin(Session session, Lease lease, std::string_view id);
    RequestStatus Status(Session session, std::string_view id) const;
    void Cancel(Session session, std::string_view id);
    // Called by the host after a cancelled preparation has actually stopped.
    void FinishCancelledPreparation(std::string_view id);

    // The owner supplies current state and performs a short owning-thread commit.
    // Disconnect/cancel and this callback are serialized by the authority lock.
    // The callback must not re-enter this object. If it throws, its outcome is
    // indeterminate because it may already have changed application state.
    void Commit(Session session, Lease lease, std::string_view id,
                const DocumentVersion& current, const std::function<void()>& commit,
                std::string result);
    // For a preparing request, the host calls this only after preparation stops.
    void Fail(Session session, Lease lease, std::string_view id, std::string error);

    // Completes a stopped worker atomically with respect to cancellation and
    // disconnect. A cancelled worker releases its preparation slot without
    // invoking commit. Call only once, on the model-owning thread.
    RequestStatus FinishPreparation(Session session, Lease lease, std::string_view id,
                                    const DocumentVersion& current,
                                    const std::function<void()>& commit,
                                    std::string result, std::string preparationError);

private:
    struct Entry {
        std::string request;
        DocumentVersion expected;
        Session session;
        Lease lease;
        RequestStatus status;
        std::stop_source stop;
    };

    void requireSession(Session session) const;
    void requireWriter(Session session, Lease lease) const;
    Entry& findRequest(std::string_view id);
    const Entry& findRequest(std::string_view id) const;
    std::optional<std::stop_source> cancelOwned(Session session);
    void setTerminal(Entry& entry, RequestState state, std::string result);

    mutable std::mutex mutex_;
    Credential credential_;
    std::string client_;
    Permission permission_;
    std::string documentId_;
    Session nextSession_ = 1;
    Lease nextLease_ = 1;
    std::set<Session> sessions_;
    std::optional<Session> writer_;
    Lease lease_ = 0;
    std::map<std::string, Entry, std::less<>> entries_;
    std::size_t active_ = 0;
    std::size_t retainedBytes_ = 0;
    std::optional<std::string> preparing_;
};

} // namespace automation
