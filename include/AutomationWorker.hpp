#pragma once

#include "AutomationOwnership.hpp"

#include <future>
#include <memory>
#include <optional>
#include <thread>

namespace automation {

struct PreparedOperation {
    std::function<void()> commit;
    std::string result;
    // Owner-thread, before entering commit authority. Must not mutate the model.
    std::function<void()> preflight;
};

// Single-worker execution primitive, not an operation dispatcher. Start and Poll
// run on the constructing thread. The preparation callable must own immutable
// input, never access the live model/renderer, and return a bounded result and
// owning-thread commit. Ownership must outlive the worker. Destruction waits for
// preparation to stop; callers should cancel and poll before shutdown.
class Worker {
public:
    using Preparation = std::function<PreparedOperation(std::stop_token)>;

    explicit Worker(Ownership& ownership);
    ~Worker();
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    void Start(Ownership::Session session, Ownership::Lease lease, std::string requestId,
               Preparation preparation);
    bool Busy() const { return future_.valid(); }
    std::optional<RequestStatus> Poll(const DocumentVersion& current);

private:
    void CheckOwner() const;

    Ownership& ownership_;
    std::thread::id ownerThread_;
    Ownership::Session session_ = 0;
    Ownership::Lease lease_ = 0;
    std::string requestId_;
    std::future<PreparedOperation> future_;
};

// Owner-thread coordination for a previously submitted request. Capture runs
// only after the gate is acquired and must return an immutable-input worker
// function. The caller still enforces resource budgets and dispatch policy.
class GatedWorker {
public:
    using AcquireGate = std::function<bool()>;
    using ReleaseGate = std::function<void()>;
    using Capture = std::function<Worker::Preparation()>;

    GatedWorker(Ownership& ownership, AcquireGate acquire, ReleaseGate release);
    ~GatedWorker();
    GatedWorker(const GatedWorker&) = delete;
    GatedWorker& operator=(const GatedWorker&) = delete;

    // Returns false if the UI cannot currently be gated. In that case the
    // queued request remains untouched and capture is not invoked.
    bool Start(Ownership::Session session, Ownership::Lease lease, std::string requestId,
               const Capture& capture);
    bool Busy() const { return worker_->Busy(); }
    std::optional<RequestStatus> Poll(const DocumentVersion& current);

private:
    void CheckOwner() const;
    void Release();

    AcquireGate acquire_;
    ReleaseGate release_;
    std::thread::id ownerThread_;
    bool gated_ = false;
    std::unique_ptr<Worker> worker_;
};

} // namespace automation
