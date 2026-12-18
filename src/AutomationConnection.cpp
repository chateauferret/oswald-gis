#include "AutomationConnection.hpp"
#include "AutomationJson.hpp"
#include "AutomationRunLog.hpp"
#include "OperationsService.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace automation {
namespace {

using Json = nlohmann::json;
constexpr std::size_t maxReplyBytes = 32768;
constexpr std::size_t maxIoCallsPerPump = 32;
constexpr std::size_t maxLayerDescriptions = 10000;

struct QueryLimit {};

void checkText(std::initializer_list<std::string_view> values) {
    std::size_t total = 0;
    for (const auto value : values) {
        if (value.size() > maxFrameBytes - total) throw QueryLimit{};
        total += value.size();
    }
}

const char* blendName(LayerBlendMode mode) {
    switch (mode) {
    case LayerBlendMode::Overlay: return "replace";
    case LayerBlendMode::Add: return "add";
    case LayerBlendMode::Subtract: return "subtract";
    case LayerBlendMode::Multiply: return "multiply";
    case LayerBlendMode::Minimum: return "minimum";
    case LayerBlendMode::Maximum: return "maximum";
    case LayerBlendMode::Custom: return "custom";
    }
    throw std::logic_error("Unknown layer blend mode.");
}

Json projectInfo(const OperationsService& operations) {
    const auto project = operations.DescribeProject();
    checkText({project.documentId, project.metadata.description, project.metadata.author,
               project.metadata.savedAt, project.activeLayerId.value_or("")});
    if (!std::isfinite(project.radiusKilometres)) {
        throw std::runtime_error("Invalid project radius.");
    }
    Json active = project.activeLayerId ? Json(*project.activeLayerId) : Json(nullptr);
    return {{"document_id", project.documentId},
            {"revision", std::to_string(project.revision)},
            {"mesh_revision", std::to_string(project.meshRevision)},
            {"radius_km", project.radiusKilometres},
            {"metadata", {{"description", project.metadata.description},
                          {"author", project.metadata.author}, {"saved_at", project.metadata.savedAt}}},
            {"active_layer_id", std::move(active)}};
}

Json layerList(const OperationsService& operations) {
    const auto layers = operations.DescribeLayers(maxLayerDescriptions, maxFrameBytes);
    Json result = Json::array();
    std::size_t serializedSize = 2;
    for (const auto& layer : layers) {
        checkText({layer.id, layer.name, layer.description, layer.colorMap, layer.selectionColorMap});
        if (!std::isfinite(layer.opacity) || layer.dataType != LayerDataType::Float32) {
            throw std::runtime_error("Invalid layer description.");
        }
        Json item = {{"id", layer.id}, {"name", layer.name}, {"description", layer.description},
                     {"visible", layer.visible}, {"opacity", layer.opacity},
                     {"blend_mode", blendName(layer.blendMode)}, {"color_map", layer.colorMap},
                     {"selection_color_map", layer.selectionColorMap}, {"data_type", "float32"},
                     {"site_count", std::to_string(layer.siteCount)},
                     {"validity_count", std::to_string(layer.validityCount)}};
        const auto bytes = item.dump().size() + 1;
        if (bytes > maxFrameBytes - serializedSize) throw QueryLimit{};
        serializedSize += bytes;
        result.push_back(std::move(item));
    }
    return result;
}

bool validId(std::string_view id) {
    return !id.empty() && id.size() <= Ownership::maxIdBytes &&
           std::all_of(id.begin(), id.end(), [](unsigned char ch) {
               return ch >= 0x21 && ch <= 0x7e;
           });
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
    throw std::logic_error("Unknown automation request state.");
}

const char* errorCode(ErrorCode code) {
    switch (code) {
    case ErrorCode::Validation: return "validation";
    case ErrorCode::Authorization: return "connection";
    case ErrorCode::Conflict: return "conflict";
    case ErrorCode::Limit: return "conflict";
    case ErrorCode::Stale: return "stale_handle";
    case ErrorCode::Cancelled: return "cancelled";
    case ErrorCode::Capability: return "capability";
    }
    throw std::logic_error("Unknown automation error code.");
}

Json errorReply(const Json& id, const char* code, const char* message) {
    return {{"type", "reply"}, {"id", id}, {"error", {{"code", code}, {"message", message},
                                                        {"details", Json::object()}}}};
}

Json selectionInfo(const OperationsService& operations) {
    const auto [active, coverage] = operations.DescribeSelection();
    return {{"active", active}, {"coverage", coverage}};
}

Json brushList() {
    return Json::array({{
        {"id", "elevation"},
        {"name", "Elevation Brush"},
        {"description", "Paint a fixed elevation using Replace, Minimum, or Maximum."},
        {"application", "elevation"}
    }});
}

Json filterList() {
    return Json::array({{
        {"id", "fill"},
        {"name", "Fill"},
        {"description", "Replace, raise, lower, minimum, or maximum the elevation."},
        {"operations", Json::array({"replace", "raise", "lower", "minimum", "maximum"})}
    }});
}

double mappingNumber(const Json& value) {
    if (!value.is_number()) throw OwnershipError(ErrorCode::Validation, "Mapping values must be numbers.");
    const double result = value.get<double>();
    if (!std::isfinite(result) || result < -32767 || result > 32767)
        throw OwnershipError(ErrorCode::Validation, "Mapping values must be finite and in [-32767, 32767].");
    return result;
}

double sampleMapping(const Json& params) {
    if (!detail::ExactFields(params, {"points", "value"}) || !params["points"].is_array() ||
        params["points"].empty() || params["points"].size() > 256)
        throw OwnershipError(ErrorCode::Validation, "Mapping requires between 1 and 256 points.");
    const double value = mappingNumber(params["value"]);
    ImCurve<double> curve;
    curve.Points.reserve(params["points"].size());
    for (const auto& item : params["points"]) {
        if (!detail::ExactFields(item, {"input", "output", "interpolation", "control"}) ||
            !item["interpolation"].is_string())
            throw OwnershipError(ErrorCode::Validation, "Invalid mapping point.");
        ImCurvePoint<double> point;
        point.Points[ImCurvePointType_Start] = {mappingNumber(item["input"]), mappingNumber(item["output"])};
        const auto& interpolation = item["interpolation"].get_ref<const std::string&>();
        if (interpolation == "linear") point.InterpolationType = ImCurveInterpolationType_Linear;
        else if (interpolation == "square") point.InterpolationType = ImCurveInterpolationType_Square;
        else if (interpolation == "quadratic") point.InterpolationType = ImCurveInterpolationType_Quadratic;
        else throw OwnershipError(ErrorCode::Validation, "Invalid mapping interpolation.");
        const auto& control = item["control"];
        if (interpolation == "quadratic") {
            if (!control.is_array() || control.size() != 2)
                throw OwnershipError(ErrorCode::Validation, "Quadratic mapping needs a control point.");
            point.Points[ImCurvePointType_Control] = {mappingNumber(control[0]), mappingNumber(control[1])};
        } else if (!control.is_null()) {
            throw OwnershipError(ErrorCode::Validation, "Only quadratic mapping accepts a control point.");
        }
        curve.Points.push_back(point);
    }
    try {
        return ValueMappingFilter(std::move(curve)).Sample(value);
    } catch (const std::invalid_argument& error) {
        throw OwnershipError(ErrorCode::Validation, error.what());
    }
}

InputPrompt parseInput(std::string_view method, const Json& params) {
    InputPrompt prompt;
    if (method == "input.data_value") {
        if (!detail::ExactFields(params, {"logarithmic"}) || !params["logarithmic"].is_boolean())
            throw OwnershipError(ErrorCode::Validation, "Invalid data value input parameters.");
        prompt.logarithmic = params["logarithmic"].get<bool>();
    } else if (method == "input.float_slider" || method == "input.integer_slider" ||
               method == "input.integer_spin") {
        const bool slider = method != "input.integer_spin";
        if (!(slider ? detail::ExactFields(params, {"minimum", "maximum", "logarithmic"})
                     : detail::ExactFields(params, {"minimum", "maximum"})) ||
            !params["minimum"].is_number() || !params["maximum"].is_number())
            throw OwnershipError(ErrorCode::Validation, "Invalid input bounds.");
        if (slider) {
            if (!params["logarithmic"].is_boolean())
                throw OwnershipError(ErrorCode::Validation, "Logarithmic setting must be boolean.");
            prompt.logarithmic = params["logarithmic"].get<bool>();
        }
        const bool floating = method == "input.float_slider";
        if (!floating && (!params["minimum"].is_number_integer() || !params["maximum"].is_number_integer()))
            throw OwnershipError(ErrorCode::Validation, "Integer bounds must be integers.");
        prompt.minimum = params["minimum"].get<double>();
        prompt.maximum = params["maximum"].get<double>();
        const double lower = floating ? -maxInputFloat : static_cast<double>(minInputInteger);
        const double upper = floating ? maxInputFloat : static_cast<double>(maxInputInteger);
        if (!std::isfinite(prompt.minimum) || !std::isfinite(prompt.maximum) ||
            prompt.minimum < lower || prompt.maximum > upper || prompt.minimum > prompt.maximum)
            throw OwnershipError(ErrorCode::Validation, "Input bounds are outside the supported range.");
        prompt.kind = floating ? InputKind::FloatSlider : method == "input.integer_slider"
            ? InputKind::IntegerSlider : InputKind::IntegerSpin;
    } else if (method == "input.choice" || method == "input.layers") {
        const bool choice = method == "input.choice";
        if (!(choice ? detail::ExactFields(params, {"choices", "multiple"})
                     : detail::ExactFields(params, {"multiple"})) ||
            !params["multiple"].is_boolean())
            throw OwnershipError(ErrorCode::Validation, "Invalid selection input parameters.");
        prompt.kind = choice ? InputKind::Choice : InputKind::Layers;
        prompt.multiple = params["multiple"].get<bool>();
        if (choice) {
            const auto& choices = params["choices"];
            if (!choices.is_array() || choices.empty() || choices.size() > maxInputOptions)
                throw OwnershipError(ErrorCode::Validation, "Invalid number of input choices.");
            std::size_t bytes = 0;
            std::set<std::string> seen;
            for (const auto& entry : choices) {
                if (!entry.is_string()) throw OwnershipError(ErrorCode::Validation, "Input choices must be strings.");
                const auto& text = entry.get_ref<const std::string&>();
                bytes += text.size();
                if (text.empty() || text.find('\0') != std::string::npos ||
                    bytes > maxInputTextBytes || !seen.insert(text).second)
                    throw OwnershipError(ErrorCode::Validation, "Input choices must be unique nonempty strings within limits.");
                prompt.options.push_back({text, text});
            }
        }
    } else {
        throw OwnershipError(ErrorCode::Capability, "Unsupported input method.");
    }
    return prompt;
}

} // namespace

ServerConnection::ServerConnection(std::unique_ptr<ByteStream> stream, Ownership& ownership,
                                   ServerHandshake::Clock::time_point acceptedAt, RunLog* diagnostics)
    : ownership_(ownership),
      handshake_(std::make_unique<ServerHandshake>(std::move(stream), ownership, acceptedAt,
                                                   false, false, std::nullopt, diagnostics != nullptr)),
      diagnostics_(diagnostics) {}

ServerConnection::ServerConnection(std::unique_ptr<ByteStream> stream, Ownership& ownership,
                                   const OperationsService& operations,
                                   ServerHandshake::Clock::time_point acceptedAt,
                                   MutationDispatch dispatch, std::optional<ApplicationConfig> config,
                                   RunLog* diagnostics, DataValueDispatch input,
                                   GeolocationQuery geolocation)
    : ownership_(ownership),
      handshake_(std::make_unique<ServerHandshake>(std::move(stream), ownership, acceptedAt, true,
                                                   static_cast<bool>(dispatch), config,
                                                   diagnostics != nullptr, static_cast<bool>(input),
                                                   static_cast<bool>(geolocation))),
      operations_(&operations), dispatch_(std::move(dispatch)), input_(std::move(input)),
      geolocation_(std::move(geolocation)), diagnostics_(diagnostics) {}

ServerConnection::~ServerConnection() = default;

std::optional<Ownership::Session> ServerConnection::Session() const {
    return state_ == ConnectionState::Ready ? handshake_->Session() : std::nullopt;
}

void ServerConnection::Close() {
    if (diagnostics_ && state_ != ConnectionState::Closed) diagnostics_->Append("connection closed");
    handshake_.reset();
    outgoing_.clear();
    deferred_.reset();
    pendingIds_.clear();
    outgoingBytes_ = 0;
    state_ = ConnectionState::Closed;
}

bool ServerConnection::Enqueue(std::string_view payload, std::string requestId) {
    if (payload.size() + 4 > maxFrameBytes) {
        return false;
    }
    auto encoded = EncodeFrame(payload);
    if (outgoing_.size() >= maxQueuedFrames || encoded.size() > maxFrameBytes - outgoingBytes_) {
        if (deferred_) return false;
        deferred_ = Outgoing{std::move(encoded), 0, std::move(requestId)};
        return true;
    }
    outgoingBytes_ += encoded.size();
    outgoing_.push_back({std::move(encoded), 0, std::move(requestId)});
    return true;
}

void ServerConnection::Process(std::string_view payload) {
    Json id = nullptr;
    std::string trackedId;
    Json response;
    std::string_view diagnosticMethod = "invalid";
    try {
        const auto request = detail::ParseJson(payload);
        if (request.is_object() && request.contains("id") && request["id"].is_string() &&
            validId(request["id"].get_ref<const std::string&>())) {
            id = request["id"];
        }
        if (!detail::ExactFields(request, {"type", "id", "method", "params"}) ||
            id.is_null() || !request["type"].is_string() || request["type"] != "request" ||
            !request["method"].is_string() || !request["params"].is_object()) {
            response = errorReply(id, "validation", "Invalid request.");
        } else {
            const auto& idText = id.get_ref<const std::string&>();
            if (pendingIds_.contains(idText)) {
                response = errorReply(id, "conflict", "Request ID is already pending.");
            } else {
                trackedId = idText;
                const auto& method = request["method"].get_ref<const std::string&>();
                const auto& params = request["params"];
                // Log only known method names, never arbitrary client text.
                for (const auto known : {"project.info", "layers.list", "selection.info",
                        "brushes.list", "brushes.describe", "filters.list", "filters.describe",
                        "request.status", "request.cancel", "writer.acquire", "writer.release",
                        "input.data_value", "input.float_slider", "input.integer_slider",
                        "input.integer_spin", "input.choice", "input.layers",
                        "input.geolocation", "mapper.sample",
                        "selection.clear", "selection.by_value", "selection.by_radius",
                        "brushes.fill", "filters.apply"}) {
                    if (method == known) diagnosticMethod = known;
                }
                if (diagnosticMethod == "invalid") diagnosticMethod = "unsupported";
                if ((method == "project.info" || method == "layers.list" ||
                     method == "selection.info" || method == "brushes.list" ||
                     method == "brushes.describe" || method == "filters.list" ||
                     method == "filters.describe") && operations_) {
                    if ((method == "project.info" || method == "layers.list" ||
                         method == "selection.info" || method == "brushes.list" ||
                         method == "filters.list") && !params.empty()) {
                        response = errorReply(id, "validation", "Invalid request parameters.");
                    } else if ((method == "brushes.describe" || method == "filters.describe") &&
                               (!detail::ExactFields(params, {"id"}) || !params["id"].is_string())) {
                        response = errorReply(id, "validation", "Invalid request parameters.");
                    } else {
                        Json result;
                        if (method == "project.info") result = projectInfo(*operations_);
                        else if (method == "layers.list") result = layerList(*operations_);
                        else if (method == "selection.info") result = selectionInfo(*operations_);
                        else if (method == "brushes.list") result = brushList();
                        else if (method == "filters.list") result = filterList();
                        else if (method == "brushes.describe" && params["id"] == "elevation") {
                            result = brushList()[0];
                        } else if (method == "filters.describe" && params["id"] == "fill") {
                            result = filterList()[0];
                        } else {
                            response = errorReply(id, "capability", "Unknown stable automation ID.");
                        }
                        if (!response.contains("error")) {
                            response = {{"type", "reply"}, {"id", id}, {"result", std::move(result)}};
                        }
                    }
                } else if (method == "mapper.sample" && operations_) {
                    response = {{"type", "reply"}, {"id", id}, {"result", sampleMapping(params)}};
                } else if (method == "input.geolocation" && geolocation_) {
                    if (!params.empty()) {
                        response = errorReply(id, "validation", "Invalid geolocation parameters.");
                    } else {
                        const auto [longitude, latitude] = geolocation_();
                        if (!std::isfinite(longitude) || longitude < -180 || longitude > 180 ||
                            !std::isfinite(latitude) || latitude < -90 || latitude > 90) {
                            throw std::runtime_error("Invalid camera geolocation.");
                        }
                        response = {{"type", "reply"}, {"id", id},
                                    {"result", {{"longitude_deg", longitude}, {"latitude_deg", latitude}}}};
                    }
                } else if (input_ && (method == "input.data_value" || method == "input.float_slider" ||
                           method == "input.integer_slider" || method == "input.integer_spin" ||
                           method == "input.choice" || method == "input.layers")) {
                    input_(*handshake_->Session(), idText, parseInput(method, params));
                    pendingIds_.insert(trackedId);
                    if (diagnostics_) diagnostics_->Append(std::string("request method=") +
                                                          std::string(diagnosticMethod) + " outcome=pending");
                    return;
                } else if (method == "request.status" || method == "request.cancel") {
                    if (!detail::ExactFields(params, {"request_id"}) ||
                        !params["request_id"].is_string() ||
                        !validId(params["request_id"].get_ref<const std::string&>())) {
                        response = errorReply(id, "validation", "Invalid request parameters.");
                    } else {
                        const auto session = *handshake_->Session();
                        const auto& target = params["request_id"].get_ref<const std::string&>();
                        if (method == "request.cancel") ownership_.Cancel(session, target);
                        const auto status = ownership_.Status(session, target);
                        response = {{"type", "reply"}, {"id", id},
                                    {"result", {{"state", stateName(status.state)},
                                                {"result", status.result}}}};
                    }
                } else if (dispatch_ && (method == "writer.acquire" || method == "writer.release" ||
                           method == "selection.clear" || method == "selection.by_value" ||
                           method == "selection.by_radius" ||
                           method == "brushes.fill" || method == "filters.apply")) {
                    response = {{"type", "reply"}, {"id", id},
                                {"result", Json::parse(dispatch_(*handshake_->Session(), idText,
                                                                 method, params.dump()))}};
                } else {
                    response = errorReply(id, "capability", "Operation is not available.");
                }
            }
        }
    } catch (const detail::InvalidJson&) {
        response = errorReply(nullptr, "validation", "Invalid request JSON.");
    } catch (const OwnershipError& error) {
        response = errorReply(id, errorCode(error.Code()), error.what());
    } catch (const QueryLimit&) {
        response = errorReply(id, "operation", "Query result exceeds resource limits.");
    } catch (const std::length_error&) {
        response = errorReply(id, "operation", "Query result exceeds resource limits.");
    } catch (const Json::exception&) {
        response = errorReply(id, "operation", "Query result cannot be encoded.");
    } catch (const std::runtime_error&) {
        response = errorReply(id, "operation", "Query could not be completed.");
    }
    std::string serialized;
    try {
        serialized = response.dump();
    } catch (const Json::exception&) {
        serialized = errorReply(id, "operation", "Request result cannot be encoded.").dump();
    }
    if (serialized.size() + 4 > maxFrameBytes) {
        serialized = errorReply(id, "operation", "Query result exceeds resource limits.").dump();
    }
    if (!Enqueue(serialized, trackedId)) {
        throw std::runtime_error("Automation reply exceeded its reserved queue capacity.");
    }
    if (!trackedId.empty()) pendingIds_.insert(std::move(trackedId));
    if (diagnostics_) {
        std::string outcome = "ok";
        if (response.contains("error")) outcome = response["error"]["code"].get<std::string>();
        diagnostics_->Append(std::string("request method=") + std::string(diagnosticMethod) +
                             " outcome=" + outcome);
    }
}

void ServerConnection::CompleteDataValue(std::string_view requestId, std::optional<int> value) {
    CompleteInput(requestId, value ? std::optional<InputValue>(std::int64_t(*value)) : std::nullopt);
}

void ServerConnection::CompleteInput(std::string_view requestId, const std::optional<InputValue>& value) {
    if (state_ != ConnectionState::Ready || !pendingIds_.contains(requestId)) {
        throw std::logic_error("Data value request is not pending.");
    }
    const Json id(requestId);
    Json reply = errorReply(id, "cancelled", "Input was cancelled.");
    if (value) {
        Json result;
        std::visit([&](const auto& item) { result = item; }, *value);
        reply = Json{{"type", "reply"}, {"id", id}, {"result", std::move(result)}};
    }
    if (!Enqueue(reply.dump(), std::string(requestId))) {
        throw std::runtime_error("Data value reply exceeded its reserved queue capacity.");
    }
}

bool ServerConnection::PublishProgress(std::string_view requestId, double fraction) {
    if (state_ != ConnectionState::Ready) throw std::logic_error("Connection is not ready.");
    if (!validId(requestId) || !std::isfinite(fraction) || fraction < 0 || fraction > 1) {
        throw std::invalid_argument("Invalid automation progress event.");
    }
    if (ownership_.Status(*handshake_->Session(), requestId).state != RequestState::Preparing) {
        throw std::logic_error("Progress requires a preparing request.");
    }
    const Json event = {{"type", "event"}, {"event", "progress"},
                        {"request_id", requestId}, {"fraction", fraction}};
    return EnqueueProgress(event.dump());
}

bool ServerConnection::PublishProgress(std::string_view requestId, const NativeProgress& progress) {
    if (state_ != ConnectionState::Ready) throw std::logic_error("Connection is not ready.");
    if (!validId(requestId) || progress.attempt == 0 || progress.memoryLimitBytes == 0) {
        throw std::invalid_argument("Invalid native preparation progress event.");
    }
    if (ownership_.Status(*handshake_->Session(), requestId).state != RequestState::Preparing) {
        throw std::logic_error("Progress requires a preparing request.");
    }
    const Json event{{"type", "event"}, {"event", "progress"}, {"request_id", requestId},
        {"phase", "preparation"}, {"stage", NativeStageName(progress.stage)},
        {"fraction", NativeStageFraction(progress.stage)}, {"attempt", progress.attempt},
        {"worker_memory_limit_bytes", std::to_string(progress.memoryLimitBytes)}};
    return EnqueueProgress(event.dump());
}

bool ServerConnection::EnqueueProgress(std::string_view encoded) {
    if (deferred_ || outgoing_.size() >= maxQueuedFrames ||
        encoded.size() + 4 > maxFrameBytes - outgoingBytes_) return false;
    return Enqueue(encoded);
}

ConnectionState ServerConnection::Pump(ServerHandshake::Clock::time_point now) {
    if (state_ == ConnectionState::Closed) return state_;
    try {
        if (state_ == ConnectionState::Handshaking) {
            const auto status = handshake_->Pump(now);
            if (status == HandshakeState::Pending) return state_;
            if (status != HandshakeState::Established) {
                if (diagnostics_) {
                    diagnostics_->Append(status == HandshakeState::TimedOut
                        ? "handshake failed reason=timeout" : "handshake failed reason=rejected_or_closed");
                }
                Close();
                return state_;
            }
            state_ = ConnectionState::Ready;
            if (diagnostics_) diagnostics_->Append("handshake established");
        }
        return PumpReady();
    } catch (...) {
        Close();
        throw;
    }
}

ConnectionState ServerConnection::PumpReady() {
    auto& stream = handshake_->Stream();
    std::size_t calls = 0;
    while (calls < maxIoCallsPerPump) {
        if (!outgoing_.empty()) {
            auto& current = outgoing_.front();
            const auto written = stream.Write(std::span(current.bytes).subspan(current.offset));
            ++calls;
            if (written.status == IoStatus::Closed) {
                Close();
                return state_;
            }
            if (written.status == IoStatus::Progress) {
                if (written.bytes == 0 || written.bytes > current.bytes.size() - current.offset) {
                    throw std::runtime_error("Invalid automation stream write result.");
                }
                current.offset += written.bytes;
                if (current.offset == current.bytes.size()) {
                    outgoingBytes_ -= current.bytes.size();
                    if (!current.requestId.empty()) pendingIds_.erase(current.requestId);
                    outgoing_.pop_front();
                    if (deferred_ && deferred_->bytes.size() <= maxFrameBytes - outgoingBytes_) {
                        outgoingBytes_ += deferred_->bytes.size();
                        outgoing_.push_back(std::move(*deferred_));
                        deferred_.reset();
                    }
                }
                continue;
            }
        }
        if (deferred_ || outgoing_.size() >= maxQueuedFrames ||
            maxReplyBytes + 4 > maxFrameBytes - outgoingBytes_) return state_;
        if (auto message = decoder_.Pop()) {
            Process(*message);
            ++calls;
            continue;
        }
        std::array<std::byte, 4096> buffer{};
        const auto read = stream.Read(buffer);
        ++calls;
        if (read.status == IoStatus::WouldBlock) return state_;
        if (read.status == IoStatus::Closed) {
            decoder_.EndOfStream();
            Close();
            return state_;
        }
        if (read.bytes == 0 || read.bytes > buffer.size()) {
            throw std::runtime_error("Invalid automation stream read result.");
        }
        decoder_.Feed(std::span(buffer).first(read.bytes));
        if (decoder_.QueuedFrames() + outgoing_.size() +
                (decoder_.HasPartialFrame() ? 1 : 0) > maxQueuedFrames) {
            throw std::length_error("Automation pending request limit exceeded.");
        }
    }
    return state_;
}

} // namespace automation
