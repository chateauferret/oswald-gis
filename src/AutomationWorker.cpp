#include "AutomationWorker.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <stdexcept>
#include <utility>

namespace automation {

Worker::Worker(Ownership& ownership)
    : ownership_(ownership), ownerThread_(std::this_thread::get_id()) {}

Worker::~Worker() {
    if (future_.valid()) {
        try {
            ownership_.DisconnectIfPresent(session_);
            future_.wait();
            ownership_.FinishCancelledPreparation(requestId_);
        } catch (...) {
            std::terminate();
        }
    }
}

void Worker::CheckOwner() const {
    if (std::this_thread::get_id() != ownerThread_) {
        throw std::logic_error("Automation worker must be controlled by its owning thread.");
    }
}

void Worker::Start(Ownership::Session session, Ownership::Lease lease, std::string requestId,
                   Preparation preparation) {
    CheckOwner();
    if (Busy() || !preparation) throw std::logic_error("Automation worker cannot start.");
    auto token = ownership_.Begin(session, lease, requestId);
    try {
        auto future = std::async(std::launch::async,
                                 [prepare = std::move(preparation), token]() mutable {
                                     return prepare(token);
                                 });
        session_ = session;
        lease_ = lease;
        requestId_ = std::move(requestId);
        future_ = std::move(future);
    } catch (...) {
        ownership_.Fail(session, lease, requestId,
            R"({"code":"operation","message":"Could not start preparation worker.","details":{}})");
        throw;
    }
}

std::optional<RequestStatus> Worker::Poll(const DocumentVersion& current) {
    CheckOwner();
    if (!Busy() || future_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return std::nullopt;
    }
    PreparedOperation prepared;
    std::string error;
    try {
        prepared = future_.get();
        if (prepared.preflight) prepared.preflight();
    } catch (const std::exception& failure) {
        error = nlohmann::json{{"code", "operation"},
            {"message", std::string(failure.what()).substr(0, 512)},
            {"details", nlohmann::json::object()}}.dump(
                -1, ' ', false, nlohmann::json::error_handler_t::replace);
    } catch (...) {
        error = R"({"code":"operation","message":"Non-standard preparation exception.","details":{}})";
    }
    if (prepared.result.size() > Ownership::maxResultBytes || (error.empty() && !prepared.commit)) {
        error = R"({"code":"operation","message":"Invalid prepared operation.","details":{}})";
        prepared.result.clear();
    }
    return ownership_.FinishPreparation(session_, lease_, requestId_, current,
                                         prepared.commit, std::move(prepared.result),
                                         std::move(error));
}

GatedWorker::GatedWorker(Ownership& ownership, AcquireGate acquire, ReleaseGate release)
    : acquire_(std::move(acquire)), release_(std::move(release)),
      ownerThread_(std::this_thread::get_id()), worker_(std::make_unique<Worker>(ownership)) {
    if (!acquire_ || !release_) throw std::invalid_argument("Automation gate callbacks are required.");
}

GatedWorker::~GatedWorker() {
    worker_.reset();
    if (gated_) Release();
}

void GatedWorker::CheckOwner() const {
    if (std::this_thread::get_id() != ownerThread_) {
        throw std::logic_error("Automation gate must be controlled by its owning thread.");
    }
}

void GatedWorker::Release() {
    release_();
    gated_ = false;
}

bool GatedWorker::Start(Ownership::Session session, Ownership::Lease lease, std::string requestId,
                        const Capture& capture) {
    CheckOwner();
    if (Busy() || gated_ || !capture) throw std::logic_error("Automation worker cannot start.");
    if (!acquire_()) return false;
    gated_ = true;
    try {
        auto preparation = capture();
        if (!preparation) throw std::invalid_argument("Automation preparation is empty.");
        worker_->Start(session, lease, std::move(requestId), std::move(preparation));
    } catch (...) {
        Release();
        throw;
    }
    return true;
}

std::optional<RequestStatus> GatedWorker::Poll(const DocumentVersion& current) {
    CheckOwner();
    try {
        auto result = worker_->Poll(current);
        if (result) Release();
        return result;
    } catch (...) {
        if (!worker_->Busy() && gated_) Release();
        throw;
    }
}

} // namespace automation
