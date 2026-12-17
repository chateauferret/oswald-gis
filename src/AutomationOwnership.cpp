#include "AutomationOwnership.hpp"

#include "AutomationTransport.hpp"

#include <algorithm>
#include <limits>
#include <utility>
#include <vector>

namespace automation {
namespace {

bool validId(std::string_view value) {
    return !value.empty() && value.size() <= Ownership::maxIdBytes &&
        std::all_of(value.begin(), value.end(), [](unsigned char ch) {
            return ch >= 0x21 && ch <= 0x7e;
        });
}

bool sameCredential(const Credential& expected, std::span<const std::byte> actual) {
    if (actual.size() != expected.size()) return false;
    unsigned difference = 0;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        difference |= std::to_integer<unsigned>(expected[i] ^ actual[i]);
    }
    return difference == 0;
}

} // namespace

Ownership::Ownership(Credential credential, std::string client, Permission permission,
                     std::string documentId)
    : credential_(credential), client_(std::move(client)), permission_(permission),
      documentId_(std::move(documentId)) {
    if (!validId(client_) || !validId(documentId_) ||
        (permission_ != Permission::ReadOnly && permission_ != Permission::Writer)) {
        throw OwnershipError(ErrorCode::Validation, "Invalid run identity or permissions.");
    }
    if (std::all_of(credential_.begin(), credential_.end(),
                    [](std::byte value) { return value == std::byte{0}; })) {
        throw OwnershipError(ErrorCode::Validation, "Invalid run credential.");
    }
}

Ownership::Session Ownership::Authenticate(std::span<const std::byte> credential,
                                           std::string_view client,
                                           unsigned protocolMajor, unsigned apiMajor) {
    std::lock_guard lock(mutex_);
    if (!sameCredential(credential_, credential) || client != client_) {
        throw OwnershipError(ErrorCode::Authorization, "Authentication failed.");
    }
    if (protocolMajor != 1 || apiMajor != 1) {
        throw OwnershipError(ErrorCode::Validation, "Incompatible protocol or API version.");
    }
    if (sessions_.size() >= maxSessions || nextSession_ == std::numeric_limits<Session>::max()) {
        throw OwnershipError(ErrorCode::Limit, "Session limit reached.");
    }
    const auto session = nextSession_++;
    sessions_.emplace(session);
    return session;
}

void Ownership::requireSession(Session session) const {
    if (!sessions_.contains(session)) {
        throw OwnershipError(ErrorCode::Authorization, "Session is not authenticated.");
    }
}

void Ownership::requireWriter(Session session, Lease lease) const {
    requireSession(session);
    if (!writer_ || *writer_ != session || lease == 0 || lease != lease_) {
        throw OwnershipError(ErrorCode::Conflict, "Writer lease is not valid.");
    }
}

std::optional<std::stop_source> Ownership::cancelOwned(Session session) {
    std::optional<std::stop_source> stop;
    for (auto& [id, entry] : entries_) {
        if (entry.session == session &&
            (entry.status.state == RequestState::Queued ||
             entry.status.state == RequestState::Preparing)) {
            if (entry.status.state == RequestState::Preparing) stop = entry.stop;
            setTerminal(entry, RequestState::Cancelled, {});
        }
    }
    return stop;
}

void Ownership::Disconnect(Session session) {
    if (!DisconnectIfPresent(session)) {
        throw OwnershipError(ErrorCode::Authorization, "Session is not authenticated.");
    }
}

bool Ownership::DisconnectIfPresent(Session session) {
    std::optional<std::stop_source> stop;
    {
        std::lock_guard lock(mutex_);
        if (!sessions_.contains(session)) return false;
        stop = cancelOwned(session);
        if (writer_ == session) {
            writer_.reset();
            lease_ = 0;
        }
        sessions_.erase(session);
    }
    if (stop) stop->request_stop();
    return true;
}

Ownership::Lease Ownership::AcquireWriter(Session session, std::string_view documentId) {
    std::lock_guard lock(mutex_);
    requireSession(session);
    if (permission_ != Permission::Writer) {
        throw OwnershipError(ErrorCode::Authorization, "Writer permission is required.");
    }
    if (documentId != documentId_ || writer_) {
        throw OwnershipError(ErrorCode::Conflict, "Document or writer lease is not available.");
    }
    if (nextLease_ == std::numeric_limits<Lease>::max()) {
        throw OwnershipError(ErrorCode::Limit, "Writer lease space exhausted.");
    }
    writer_ = session;
    lease_ = nextLease_++;
    return lease_;
}

void Ownership::ReleaseWriter(Session session, Lease lease) {
    std::optional<std::stop_source> stop;
    {
        std::lock_guard lock(mutex_);
        requireWriter(session, lease);
        stop = cancelOwned(session);
        writer_.reset();
        lease_ = 0;
    }
    if (stop) stop->request_stop();
}

bool Ownership::IsWriterActive() const {
    std::lock_guard lock(mutex_);
    return writer_.has_value();
}

void Ownership::CheckWriter(Session session, Lease lease) const {
    std::lock_guard lock(mutex_);
    requireWriter(session, lease);
}

Ownership::Entry& Ownership::findRequest(std::string_view id) {
    const auto found = entries_.find(id);
    if (found == entries_.end()) throw OwnershipError(ErrorCode::Stale, "Unknown request ID.");
    return found->second;
}

const Ownership::Entry& Ownership::findRequest(std::string_view id) const {
    const auto found = entries_.find(id);
    if (found == entries_.end()) throw OwnershipError(ErrorCode::Stale, "Unknown request ID.");
    return found->second;
}

RequestStatus Ownership::Submit(Session session, Lease lease, std::string id,
                                std::string canonicalRequest, DocumentVersion expected) {
    std::lock_guard lock(mutex_);
    requireWriter(session, lease);
    if (!validId(id) || canonicalRequest.empty() ||
        canonicalRequest.size() > maxFrameBytes || expected.id != documentId_) {
        throw OwnershipError(ErrorCode::Validation, "Invalid request ID, body, or document.");
    }
    const auto found = entries_.find(id);
    if (found != entries_.end()) {
        if (found->second.request != canonicalRequest || found->second.expected != expected) {
            throw OwnershipError(ErrorCode::Conflict, "Request ID was reused with different input.");
        }
        return found->second.status;
    }
    const auto bytes = id.size() + canonicalRequest.size() + expected.id.size() + maxResultBytes;
    if (entries_.size() >= maxRequests || active_ >= maxQueuedFrames ||
        bytes > maxRetainedBytes - retainedBytes_) {
        throw OwnershipError(ErrorCode::Limit, "Request retention or queue limit reached.");
    }
    entries_.emplace(std::move(id), Entry{std::move(canonicalRequest), std::move(expected),
                                         session, lease, {RequestState::Queued, {}}, {}});
    retainedBytes_ += bytes;
    ++active_;
    return {RequestState::Queued, {}};
}

std::stop_token Ownership::Begin(Session session, Lease lease, std::string_view id) {
    std::lock_guard lock(mutex_);
    requireWriter(session, lease);
    auto& entry = findRequest(id);
    if (entry.session != session || entry.lease != lease ||
        entry.status.state != RequestState::Queued) {
        throw OwnershipError(ErrorCode::Conflict, "Request cannot begin preparation.");
    }
    if (preparing_) {
        throw OwnershipError(ErrorCode::Conflict, "Another mutation is preparing.");
    }
    preparing_ = std::string(id);
    entry.status.state = RequestState::Preparing;
    return entry.stop.get_token();
}

RequestStatus Ownership::Status(Session session, std::string_view id) const {
    std::lock_guard lock(mutex_);
    requireSession(session);
    return findRequest(id).status;
}

void Ownership::setTerminal(Entry& entry, RequestState state, std::string result) {
    entry.status.state = state;
    entry.status.result = std::move(result);
    --active_;
}

void Ownership::Cancel(Session session, std::string_view id) {
    std::optional<std::stop_source> stop;
    {
        std::lock_guard lock(mutex_);
        requireSession(session);
        auto& entry = findRequest(id);
        if (entry.session != session || (entry.status.state != RequestState::Queued &&
                                         entry.status.state != RequestState::Preparing)) {
            throw OwnershipError(ErrorCode::Conflict, "Request cannot be cancelled.");
        }
        if (entry.status.state == RequestState::Preparing) stop = entry.stop;
        setTerminal(entry, RequestState::Cancelled, {});
    }
    if (stop) stop->request_stop();
}

void Ownership::FinishCancelledPreparation(std::string_view id) {
    std::lock_guard lock(mutex_);
    if (!preparing_ || *preparing_ != id ||
        findRequest(id).status.state != RequestState::Cancelled) {
        throw OwnershipError(ErrorCode::Conflict, "No cancelled preparation to finish.");
    }
    preparing_.reset();
}

void Ownership::Commit(Session session, Lease lease, std::string_view id,
                       const DocumentVersion& current, const std::function<void()>& commit,
                       std::string result) {
    std::lock_guard lock(mutex_);
    requireWriter(session, lease);
    auto& entry = findRequest(id);
    if (entry.session != session || entry.lease != lease ||
        entry.status.state != RequestState::Preparing) {
        throw OwnershipError(ErrorCode::Conflict, "Request does not have commit authority.");
    }
    if (entry.expected != current) {
        preparing_.reset();
        setTerminal(entry, RequestState::Failed, {});
        throw OwnershipError(ErrorCode::Stale, "Document changed before commit.");
    }
    if (!commit || result.size() > maxResultBytes) {
        throw OwnershipError(ErrorCode::Validation, "Invalid commit or result.");
    }
    try {
        commit();
    } catch (...) {
        preparing_.reset();
        setTerminal(entry, RequestState::Indeterminate, {});
        throw;
    }
    preparing_.reset();
    setTerminal(entry, RequestState::Committed, std::move(result));
}

void Ownership::Fail(Session session, Lease lease, std::string_view id, std::string error) {
    std::lock_guard lock(mutex_);
    requireWriter(session, lease);
    auto& entry = findRequest(id);
    if (entry.session != session || entry.lease != lease ||
        (entry.status.state != RequestState::Queued &&
         entry.status.state != RequestState::Preparing) || error.size() > maxResultBytes) {
        throw OwnershipError(ErrorCode::Conflict, "Request cannot be failed.");
    }
    if (entry.status.state == RequestState::Preparing) preparing_.reset();
    setTerminal(entry, RequestState::Failed, std::move(error));
}

RequestStatus Ownership::FinishPreparation(Session session, Lease lease, std::string_view id,
                                            const DocumentVersion& current,
                                            const std::function<void()>& commit,
                                            std::string result, std::string preparationError) {
    std::lock_guard lock(mutex_);
    auto& entry = findRequest(id);
    if (!preparing_ || *preparing_ != id || entry.session != session || entry.lease != lease) {
        throw OwnershipError(ErrorCode::Conflict, "Preparation does not own the execution slot.");
    }
    if (entry.status.state == RequestState::Cancelled) {
        preparing_.reset();
        return entry.status;
    }
    requireWriter(session, lease);
    if (entry.status.state != RequestState::Preparing) {
        throw OwnershipError(ErrorCode::Conflict, "Request is not preparing.");
    }
    if (result.size() > maxResultBytes || preparationError.size() > maxResultBytes ||
        (preparationError.empty() && !commit)) {
        throw OwnershipError(ErrorCode::Validation, "Invalid prepared result.");
    }
    if (!preparationError.empty()) {
        preparing_.reset();
        setTerminal(entry, RequestState::Failed, std::move(preparationError));
        return entry.status;
    }
    if (entry.expected != current) {
        preparing_.reset();
        setTerminal(entry, RequestState::Failed,
            R"({"code":"conflict","message":"Document changed before commit.","details":{}})");
        return entry.status;
    }
    try {
        commit();
    } catch (...) {
        preparing_.reset();
        setTerminal(entry, RequestState::Indeterminate, {});
        throw;
    }
    preparing_.reset();
    setTerminal(entry, RequestState::Committed, std::move(result));
    return entry.status;
}

void Ownership::DisconnectAll() {
    std::vector<std::stop_source> stops;
    {
        std::lock_guard lock(mutex_);
        for (const auto session : sessions_) {
            for (auto& [id, entry] : entries_) {
                if (entry.session == session &&
                    (entry.status.state == RequestState::Queued ||
                     entry.status.state == RequestState::Preparing)) {
                    if (entry.status.state == RequestState::Preparing) {
                        stops.push_back(entry.stop);
                    }
                    setTerminal(entry, RequestState::Cancelled, {});
                }
            }
        }
        writer_.reset();
        lease_ = 0;
        sessions_.clear();
    }
    for (auto& stop : stops) stop.request_stop();
}

} // namespace automation
