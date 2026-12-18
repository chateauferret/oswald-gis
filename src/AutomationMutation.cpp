#include "AutomationMutation.hpp"
#include "AutomationJson.hpp"

#include <charconv>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace automation {
namespace {

using Json = nlohmann::json;

[[noreturn]] void reject(ErrorCode code, const char* text) {
    throw OwnershipError(code, text);
}

std::uint64_t decimal(const Json& value) {
    if (!value.is_string()) reject(ErrorCode::Validation, "Expected canonical uint64 string.");
    const auto& text = value.get_ref<const std::string&>();
    std::uint64_t result = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
    if (text.empty() || (text.size() > 1 && text[0] == '0') ||
        text[0] < '0' || text[0] > '9' || parsed.ec != std::errc{} ||
        parsed.ptr != text.data() + text.size()) {
        reject(ErrorCode::Validation, "Expected canonical uint64 string.");
    }
    return result;
}

std::string text(const Json& value) {
    if (!value.is_string() || value.get_ref<const std::string&>().empty()) {
        reject(ErrorCode::Validation, "Expected nonempty identifier string.");
    }
    return value.get<std::string>();
}

double number(const Json& value, double lower, double upper) {
    if (!value.is_number()) reject(ErrorCode::Validation, "Expected numeric setting.");
    const auto result = value.get<double>();
    if (!std::isfinite(result) || result < lower || result > upper) {
        reject(ErrorCode::Validation, "Numeric setting is outside its supported range.");
    }
    return result;
}

std::uint32_t choice(const Json& value, std::initializer_list<std::string_view> choices) {
    const auto selected = text(value);
    std::uint32_t index = 0;
    for (const auto candidate : choices) {
        if (selected == candidate) return index;
        ++index;
    }
    reject(ErrorCode::Validation, "Unsupported operation setting.");
}

const char* stateName(RequestState state) {
    switch (state) {
    case RequestState::Queued: return "queued";
    case RequestState::Preparing: return "preparing";
    case RequestState::Committed: return "committed";
    case RequestState::Failed: return "failed";
    case RequestState::Cancelled: return "cancelled";
    case RequestState::Indeterminate: return "indeterminate";
    }
    throw std::logic_error("Invalid request state.");
}

std::string statusJson(const RequestStatus& status) {
    return Json{{"state", stateName(status.state)}, {"result", status.result}}.dump();
}

struct Job {
    std::optional<SelectionOperationInput> selection;
    std::optional<TerrainOperationInput> terrain;
    std::optional<NativeResult> native;
    std::optional<PreparedSelectionOperation> selected;
    std::optional<PreparedTerrainOperation> painted;
};

} // namespace

MutationDispatcher::MutationDispatcher(
    OperationsService& operations, Ownership& owner, MemoryBudget& budget,
    std::size_t historyLimit, std::filesystem::path executable,
    GatedWorker::AcquireGate acquire, GatedWorker::ReleaseGate release, RunLog& diagnostics)
    : operations_(operations), owner_(owner), budget_(budget), historyLimit_(historyLimit),
      executable_(std::move(executable)), diagnostics_(diagnostics),
      worker_(owner, std::move(acquire), std::move(release)) {}

std::string MutationDispatcher::Dispatch(Ownership::Session session, std::string_view id,
                                         std::string_view method, std::string_view parameters) {
    const auto params = detail::ParseJson(parameters);
    if (method == "writer.acquire") {
        if (!detail::ExactFields(params, {"document_id"})) reject(ErrorCode::Validation, "Invalid lease request.");
        return Json{{"writer_lease_id", std::to_string(owner_.AcquireWriter(
            session, text(params["document_id"])))}}.dump();
    }
    if (method == "writer.release") {
        if (!detail::ExactFields(params, {"writer_lease_id"})) reject(ErrorCode::Validation, "Invalid lease release.");
        owner_.ReleaseWriter(session, decimal(params["writer_lease_id"]));
        return "{}";
    }
    NativeSettings settings;
    auto operationParams = params;
    for (const auto* key : {"document_id", "expected_revision", "expected_mesh_revision", "writer_lease_id"}) {
        if (!params.contains(key)) reject(ErrorCode::Validation, "Missing mutation precondition.");
        operationParams.erase(key);
    }
    const auto lease = decimal(params["writer_lease_id"]);
    owner_.CheckWriter(session, lease);
    const DocumentVersion expected{text(params["document_id"]), decimal(params["expected_revision"]),
                                   decimal(params["expected_mesh_revision"])};
    std::string target;
    if (method == "selection.clear") {
        if (!operationParams.empty()) reject(ErrorCode::Validation, "Invalid clear parameters.");
    } else if (method == "selection.by_value") {
        if (!detail::ExactFields(operationParams, {"layer", "minimum_ft", "maximum_ft", "feather_percent"})) {
            reject(ErrorCode::Validation, "Invalid selection parameters.");
        }
        settings.operation = NativeOperation::SelectByValue;
        target = text(params["layer"]);
        settings.value = number(params["minimum_ft"], -32767, 32767);
        settings.maximum = number(params["maximum_ft"], settings.value, 32767);
        settings.feather = number(params["feather_percent"], 0, 100);
    } else if (method == "selection.by_radius") {
        if (!detail::ExactFields(operationParams,
                {"longitude_deg", "latitude_deg", "radius_km", "falloff_percent"})) {
            reject(ErrorCode::Validation, "Invalid radius selection parameters.");
        }
        settings.operation = NativeOperation::SelectByRadius;
        settings.longitude = number(params["longitude_deg"], -180, 180);
        settings.latitude = number(params["latitude_deg"], -90, 90);
        settings.radius = number(params["radius_km"], 0, std::numeric_limits<double>::max());
        if (settings.radius == 0) reject(ErrorCode::Validation, "Selection radius must be positive.");
        settings.feather = number(params["falloff_percent"], 0, 100);
    } else if (method == "brushes.fill") {
        if (!detail::ExactFields(operationParams, {"layer", "brush", "parameters"}) ||
            !detail::ExactFields(params["parameters"], {"Operation", "Elevation"})) {
            reject(ErrorCode::Validation, "Invalid brush parameters.");
        }
        if (text(params["brush"]) != "elevation") reject(ErrorCode::Capability, "Unsupported brush.");
        settings.operation = NativeOperation::Elevation;
        target = text(params["layer"]);
        settings.mode = choice(params["parameters"]["Operation"], {"Replace", "Minimum", "Maximum"});
        settings.value = number(params["parameters"]["Elevation"], -32767, 32767);
    } else if (method == "filters.apply") {
        if (!detail::ExactFields(operationParams, {"layer", "id", "operation", "value_ft"})) {
            reject(ErrorCode::Validation, "Invalid filter parameters.");
        }
        if (text(params["id"]) != "fill") reject(ErrorCode::Capability, "Unsupported filter.");
        settings.operation = NativeOperation::Fill;
        target = text(params["layer"]);
        settings.mode = choice(params["operation"], {"replace", "raise", "lower", "minimum", "maximum"});
        settings.value = number(params["value_ft"], -32767, 32767);
    } else {
        reject(ErrorCode::Capability, "Unsupported mutation.");
    }
    const auto canonical = Json{{"method", method}, {"params", params}}.dump();
    // Deduplication precedes busy/revision checks, including completed requests.
    bool existing = true;
    try { (void)owner_.Status(session, id); }
    catch (const OwnershipError& error) {
        if (error.Code() != ErrorCode::Stale) throw;
        existing = false;
    }
    if (existing) return statusJson(owner_.Submit(session, lease, std::string(id), canonical, expected));
    const auto current = operations_.DescribeProject();
    if (expected != DocumentVersion{current.documentId, current.revision, current.meshRevision}) {
        reject(ErrorCode::Conflict, "Document or mesh revision has changed.");
    }
    if (!target.empty() && current.activeLayerId != target) {
        const auto layers = operations_.DescribeLayers();
        if (std::none_of(layers.begin(), layers.end(), [&](const auto& layer) { return layer.id == target; })) {
            reject(ErrorCode::Stale, "Stale or unknown layer.");
        }
        reject(ErrorCode::Capability, "Only the active layer can be targeted.");
    }
    if (worker_.Busy()) reject(ErrorCode::Conflict, "A native preparation is still running.");
    {
        std::lock_guard lock(progressMutex_);
        progressBegin_ = progressSize_ = 0;
    }
    const bool terrain = settings.operation == NativeOperation::Elevation || settings.operation == NativeOperation::Fill;
    const auto capture = operations_.CaptureAutomation(target);
    const auto job = std::make_shared<Job>();
    const auto started = worker_.Start(session, lease, std::string(id), [&, capture]() mutable -> Worker::Preparation {
        try {
            if (terrain) job->terrain.emplace(operations_.CaptureTerrain(budget_, std::move(capture)));
            else job->selection.emplace(operations_.CaptureSelection(budget_, std::move(capture)));
            if (terrain || settings.operation != NativeOperation::ClearSelection ||
                job->selection->snapshot->HasSelection()) {
                operations_.CheckHistoryBudget(operations_.HistoryBytesUpperBound(terrain), historyLimit_);
            }
        } catch (const std::length_error&) {
            reject(ErrorCode::Conflict, "Operation exceeds a configured memory budget.");
        }
        (void)owner_.Submit(session, lease, std::string(id), canonical, expected);
        return [this, job, settings, terrain](std::stop_token stop) {
            const auto& snapshot = terrain ? job->terrain->snapshot : job->selection->snapshot;
            const auto& validity = terrain ? job->terrain->validity : job->selection->validity;
            job->native.emplace(PrepareInNativeProcess(executable_, *snapshot, validity, settings, budget_, stop,
                [this](const NativeProgress& progress) { RecordProgress(progress); }));
            std::vector<float> before;
            before.reserve(snapshot->GetVertices().size());
            for (const auto& vertex : snapshot->GetVertices()) {
                before.push_back(terrain ? vertex.elevation : vertex.selectionWeight);
            }
            bool changed;
            if (terrain) {
                changed = before != job->native->values || validity != job->native->validity;
                job->painted.emplace(PreparedTerrainOperation{std::move(*job->terrain), std::move(before),
                    std::move(job->native->values), std::move(job->native->validity), changed});
            } else {
                const bool active = settings.operation != NativeOperation::ClearSelection;
                const bool history = active || snapshot->HasSelection();
                changed = history && (snapshot->HasSelection() != active || before != job->native->values);
                job->selected.emplace(PreparedSelectionOperation{std::move(*job->selection), std::move(before),
                    std::move(job->native->values), active, changed, history});
            }
            return PreparedOperation{
                [this, job, terrain] {
                    if (terrain) operations_.CommitTerrain(std::move(*job->painted), historyLimit_);
                    else operations_.CommitSelection(std::move(*job->selected), historyLimit_);
                },
                Json{{"changed", changed}}.dump(),
                [this, job, terrain] {
                    // Flush the final milestone after future completion and
                    // before commit, closing the race with the preceding pump.
                    PublishProgress();
                    if (terrain && job->painted->changed) {
                        operations_.CheckHistoryBudget(OperationsService::TerrainHistoryBytes(*job->painted), historyLimit_);
                    } else if (!terrain && job->selected->recordHistory) {
                        operations_.CheckHistoryBudget(OperationsService::SelectionHistoryBytes(*job->selected), historyLimit_);
                    }
                }};
        };
    });
    if (!started) reject(ErrorCode::Conflict, "UI cannot currently admit an automation edit.");
    progressSession_ = session;
    progressRequest_ = id;
    return statusJson(owner_.Status(session, id));
}

void MutationDispatcher::RecordProgress(const NativeProgress& progress) {
    std::lock_guard lock(progressMutex_);
    if (progressSize_ == progress_.size()) {
        progressBegin_ = (progressBegin_ + 1) % progress_.size();
        --progressSize_;
    }
    progress_[(progressBegin_ + progressSize_) % progress_.size()] = progress;
    ++progressSize_;
}

void MutationDispatcher::PublishProgress() {
    if (progressRequest_.empty()) return;
    bool preparing = false;
    try {
        preparing = owner_.Status(progressSession_, progressRequest_).state == RequestState::Preparing;
    } catch (const OwnershipError& error) {
        if (error.Code() != ErrorCode::Authorization) throw;
    }
    // Copy and release the mutex before any socket/JSON work. Slow clients must
    // never make the native coordinator wait for network delivery.
    std::array<NativeProgress, 32> pending;
    std::size_t count = 0;
    {
        std::lock_guard lock(progressMutex_);
        if (preparing) {
            count = progressSize_;
            for (std::size_t i = 0; i < count; ++i) {
                pending[i] = progress_[(progressBegin_ + i) % progress_.size()];
            }
        }
        progressBegin_ = progressSize_ = 0;
    }
    bool delivering = true;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& progress = pending[i];
        diagnostics_.Append(std::string("native stage=") + NativeStageName(progress.stage) +
            " attempt=" + std::to_string(progress.attempt) +
            " worker_memory_limit_bytes=" + std::to_string(progress.memoryLimitBytes));
        if (delivering) delivering = publisher_(progressSession_, progressRequest_, progress);
    }
}

void MutationDispatcher::Poll(ProgressPublisher publish) {
    publisher_ = std::move(publish);
    PublishProgress();
    const auto current = operations_.DescribeProject();
    if (const auto result = worker_.Poll({current.documentId, current.revision, current.meshRevision})) {
        diagnostics_.Append(std::string("mutation finished state=") + stateName(result->state));
    }
}

} // namespace automation
