#pragma once

#include "AutomationNativeProcess.hpp"
#include "AutomationWorker.hpp"
#include "AutomationRunLog.hpp"
#include "OperationsService.hpp"

#include <array>
#include <mutex>

namespace automation {

class MutationDispatcher {
public:
    MutationDispatcher(OperationsService& operations, Ownership& owner, MemoryBudget& budget,
                       std::size_t historyLimit, std::filesystem::path executable,
                       GatedWorker::AcquireGate acquire, GatedWorker::ReleaseGate release,
                       RunLog& diagnostics);
    // Returns a serialized status object. All entry points run between UI frames.
    std::string Dispatch(Ownership::Session session, std::string_view id,
                         std::string_view method, std::string_view parameters);
    using ProgressPublisher = std::function<bool(
        Ownership::Session, std::string_view, const NativeProgress&)>;
    void Poll(ProgressPublisher publish);

private:
    void PublishProgress();
    void RecordProgress(const NativeProgress& progress);
    OperationsService& operations_;
    Ownership& owner_;
    MemoryBudget& budget_;
    std::size_t historyLimit_;
    std::filesystem::path executable_;
    RunLog& diagnostics_;
    // Fixed storage bounds reporting independently of preparation duration/retries.
    std::mutex progressMutex_;
    std::array<NativeProgress, 32> progress_{};
    std::size_t progressBegin_ = 0;
    std::size_t progressSize_ = 0;
    Ownership::Session progressSession_ = 0;
    std::string progressRequest_;
    ProgressPublisher publisher_;
    // Destroy the worker before its reporting storage.
    GatedWorker worker_;
};

} // namespace automation
