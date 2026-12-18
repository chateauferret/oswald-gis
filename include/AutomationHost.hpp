#pragma once

#include "AutomationConnection.hpp"
#include "AutomationBudget.hpp"
#include "ApplicationConfig.hpp"
#include "AutomationWorker.hpp"
#include "AutomationRunLog.hpp"

#include <functional>
#include <thread>
#include <vector>

class OperationsService;

namespace automation {

class MutationDispatcher;
// One editor-owned run. All methods must be called on the constructing thread.
// The service and reporter must remain valid until the host is destroyed.
class Host {
public:
    using Reporter = std::function<void(std::string_view)>;
    using DataValuePrompt = InputPrompt;

    Host(OperationsService& operations, const ApplicationConfig& config, Reporter reporter,
         GatedWorker::AcquireGate acquire = {}, GatedWorker::ReleaseGate release = {},
         std::filesystem::path nativeExecutable = {});
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    // The returned one-shot pipe must be passed privately to the managed child.
    // Starting a run does not launch a managed Python runner. Mutation support
    // requires the UI gate callbacks and native worker executable.
    CredentialPipe Start(std::string client, Permission permission);
    void Pump(ServerHandshake::Clock::time_point now = ServerHandshake::Clock::now());
    void Stop();
    void EnableDataValueInput();
    void SetGeolocationQuery(ServerConnection::GeolocationQuery query);
    std::optional<DataValuePrompt> PendingDataValue() const;
    void CompleteDataValue(std::uint64_t token, std::optional<int> value);
    std::optional<InputPrompt> PendingInput() const;
    void CompleteInput(std::uint64_t token, std::optional<InputValue> value);
    bool Running() const { return owner_ != nullptr; }
    MemoryBudget& PreparationBudget() { return preparationBudget_; }
    std::size_t HistoryLimitBytes() const { return historyLimitBytes_; }
    // Owner-thread inspection, retained after Stop until the next successful Start.
    const RunLog& Diagnostics() const;

private:
    void CheckOwner() const;
    void BeginDataValue(Ownership::Session session, std::string_view id, InputPrompt prompt);

    struct DataValueRequest {
        Ownership::Session session;
        std::string id;
        DataValuePrompt prompt;
        bool completed = false;
        std::optional<InputValue> value;
    };

    OperationsService& operations_;
    MemoryBudget preparationBudget_;
    std::size_t historyLimitBytes_;
    Reporter reporter_;
    std::thread::id thread_;
    GatedWorker::AcquireGate acquire_;
    GatedWorker::ReleaseGate release_;
    std::filesystem::path nativeExecutable_;
    std::string documentId_;
    RunLog diagnostics_;
    std::unique_ptr<Listener> listener_;
    std::unique_ptr<Ownership> owner_;
    std::unique_ptr<MutationDispatcher> mutations_;
    std::vector<std::unique_ptr<ServerConnection>> connections_;
    bool dataValueEnabled_ = false;
    ServerConnection::GeolocationQuery geolocation_;
    std::uint64_t nextDataValueToken_ = 0;
    std::optional<DataValueRequest> dataValue_;
};

} // namespace automation
