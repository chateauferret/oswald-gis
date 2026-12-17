#include "AutomationTransport.hpp"
#include "AutomationBudget.hpp"
#include "AutomationOwnership.hpp"
#include "AutomationWorker.hpp"

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename Action>
void expectFailure(Action action) {
    bool failed = false;
    try { action(); } catch (const std::exception&) { failed = true; }
    check(failed, "Expected transport operation to fail.");
}

void testFraming() {
    automation::FrameDecoder decoder;
    const auto first = automation::EncodeFrame(R"({"id":"1"})");
    const auto second = automation::EncodeFrame(R"({"id":"2"})");
    for (const auto byte : first) decoder.Feed(std::span(&byte, 1));
    decoder.Feed(second);
    check(decoder.Pop() == R"({"id":"1"})" &&
              decoder.Pop() == R"({"id":"2"})" && !decoder.Pop(),
          "Fragmented or consecutive frames decoded incorrectly.");
    decoder.EndOfStream();
    expectFailure([&] { automation::EncodeFrame(""); });
    expectFailure([&] { automation::EncodeFrame(std::string(automation::maxFrameBytes + 1, 'x')); });

    automation::FrameDecoder partial;
    partial.Feed(std::span(first).first(3));
    expectFailure([&] { partial.EndOfStream(); });
    automation::FrameDecoder partialPayload;
    partialPayload.Feed(std::span(first).first(first.size() - 1));
    expectFailure([&] { partialPayload.EndOfStream(); });
    automation::FrameDecoder oversized;
    const std::array header{std::byte{0}, std::byte{0x10}, std::byte{0}, std::byte{1}};
    expectFailure([&] { oversized.Feed(header); });
    automation::FrameDecoder empty;
    const std::array zero{std::byte{0}, std::byte{0}, std::byte{0}, std::byte{0}};
    expectFailure([&] { empty.Feed(zero); });

    automation::FrameDecoder limit;
    const auto one = automation::EncodeFrame("x");
    for (std::size_t i = 0; i < automation::maxQueuedFrames; ++i) limit.Feed(one);
    expectFailure([&] { limit.Feed(one); });
    automation::FrameDecoder maxFrame;
    const std::string body(automation::maxFrameBytes, 'x');
    maxFrame.Feed(automation::EncodeFrame(body));
    check(maxFrame.Pop() == body, "Maximum-sized frame was not accepted.");
    maxFrame.Feed(automation::EncodeFrame(body));
    expectFailure([&] { maxFrame.Feed(one); });
}

void testMemoryBudget() {
    using namespace automation;
    MemoryEstimate estimate;
    estimate.Add(10, 4);
    estimate.Add(3, 20);
    check(estimate.Bytes() == 100, "Memory estimate is incorrect.");
    expectFailure([&] { estimate.Add(std::numeric_limits<std::size_t>::max(), 2); });
    expectFailure([&] { estimate.Add(std::numeric_limits<std::size_t>::max(), 1); });
    check(estimate.Bytes() == 100, "Overflow modified the memory estimate.");

    MemoryBudget budget(100);
    auto first = budget.Reserve(60);
    auto second = budget.Reserve(40);
    check(budget.Reserved() == 100, "Exact budget was not reserved.");
    expectFailure([&] { (void)budget.Reserve(1); });
    auto moved = std::move(first);
    check(first.Bytes() == 0 && moved.Bytes() == 60 && budget.Reserved() == 100,
          "Moving a reservation changed the total.");
    second = std::move(moved);
    check(budget.Reserved() == 60 && second.Bytes() == 60,
          "Reservation move assignment did not release its previous reservation.");
    second.Release();
    second.Release();
    check(budget.Reserved() == 0, "Released memory was not returned exactly once.");
    auto maximum = budget.Reserve(100);
    check(maximum.Bytes() == 100, "Released budget could not be reused.");
    maximum.Release();
    auto growing = budget.Reserve(10);
    growing.GrowTo(100);
    check(growing.Bytes() == 100 && budget.Available() == 0,
          "Growth did not charge the exact configured ceiling.");
    expectFailure([&] { growing.GrowTo(101); });
    check(growing.Bytes() == 100 && budget.Reserved() == 100,
          "Rejected growth changed the reservation.");
    expectFailure([&] { growing.GrowTo(99); });
    growing.Release();
    expectFailure([&] { growing.GrowTo(1); });
    check(budget.Reserved() == 0 && budget.Available() == 100,
          "Grown reservation did not release its full charge.");
}

void testUnixTransport() {
    auto listener = automation::CreatePrivateUnixListener();
    const auto path = listener->Endpoint();
    const auto directory = std::filesystem::path(path).parent_path();
    struct stat status{};
    check(stat(directory.c_str(), &status) == 0 && (status.st_mode & 0777) == 0700,
          "Automation directory is not private.");
    check(stat(path.c_str(), &status) == 0 && S_ISSOCK(status.st_mode) &&
              (status.st_mode & 0777) == 0600, "Automation socket is not private.");
    check(!listener->Accept(), "Empty listener unexpectedly accepted a connection.");

    const int client = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    check(client >= 0, "Could not create test socket.");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    check(connect(client, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0,
          "Could not connect test socket.");
    auto server = listener->Accept();
    check(server != nullptr, "Could not accept same-user test peer.");
    std::array<std::byte, 64> buffer{};
    check(server->Read(buffer).status == automation::IoStatus::WouldBlock,
          "An idle socket did not return WouldBlock.");
    const auto message = automation::EncodeFrame("request");
    check(send(client, message.data(), message.size(), MSG_NOSIGNAL) ==
              static_cast<ssize_t>(message.size()), "Could not send test frame.");
    const auto read = server->Read(buffer);
    check(read.status == automation::IoStatus::Progress && read.bytes == message.size(),
          "Server did not read the frame.");
    automation::FrameDecoder decoder;
    decoder.Feed(std::span(buffer).first(read.bytes));
    check(decoder.Pop() == "request", "Socket frame content was incorrect.");
    const auto reply = automation::EncodeFrame("reply");
    const auto written = server->Write(reply);
    check(written.status == automation::IoStatus::Progress && written.bytes == reply.size(),
          "Server did not write the reply.");
    check(recv(client, buffer.data(), buffer.size(), 0) == static_cast<ssize_t>(reply.size()) &&
              std::equal(reply.begin(), reply.end(), buffer.begin()),
          "Client received an incorrect reply.");
    close(client);
    check(server->Read(buffer).status == automation::IoStatus::Closed,
          "Peer disconnect was not detected.");
    listener.reset();
    check(!std::filesystem::exists(path) && !std::filesystem::exists(directory),
          "Private socket endpoint was not removed.");
}

template <typename Action>
void expectOwnershipError(automation::ErrorCode expected, Action action) {
    try {
        action();
    } catch (const automation::OwnershipError& error) {
        check(error.Code() == expected, "Unexpected ownership error.");
        return;
    }
    throw std::runtime_error("Expected ownership operation to fail.");
}

void testOwnership() {
    using namespace automation;
    const auto credential = GenerateCredential();
    auto incorrect = credential;
    incorrect[0] ^= std::byte{1};
    Ownership owner(credential, "client", Permission::Writer, "document");
    expectOwnershipError(ErrorCode::Authorization, [&] {
        owner.Authenticate(incorrect, "client", 1, 1);
    });
    expectOwnershipError(ErrorCode::Authorization, [&] {
        owner.Authenticate(credential, "other", 1, 1);
    });
    expectOwnershipError(ErrorCode::Validation, [&] {
        owner.Authenticate(credential, "client", 2, 1);
    });
    const auto first = owner.Authenticate(credential, "client", 1, 1);
    const auto second = owner.Authenticate(credential, "client", 1, 1);
    const auto lease = owner.AcquireWriter(first, "document");
    check(owner.IsWriterActive(), "Writer was not acquired.");
    expectOwnershipError(ErrorCode::Conflict, [&] { owner.AcquireWriter(second, "document"); });
    const DocumentVersion version{"document", 3, 5};
    check(owner.Submit(first, lease, "one", "request", version).state == RequestState::Queued,
          "Request was not queued.");
    check(owner.Submit(first, lease, "one", "request", version).state == RequestState::Queued,
          "Duplicate request was not reconciled.");
    expectOwnershipError(ErrorCode::Conflict, [&] {
        owner.Submit(first, lease, "one", "different", version);
    });
    const auto firstStop = owner.Begin(first, lease, "one");
    owner.Submit(first, lease, "two", "second", version);
    expectOwnershipError(ErrorCode::Conflict, [&] { owner.Begin(first, lease, "two"); });
    owner.Cancel(first, "one");
    check(firstStop.stop_requested(), "Cancellation was not signalled to preparation.");
    bool cancelledCommitRan = false;
    expectOwnershipError(ErrorCode::Conflict, [&] {
        owner.Commit(first, lease, "one", version, [&] { cancelledCommitRan = true; }, "");
    });
    check(!cancelledCommitRan, "Cancelled request was allowed to commit.");
    expectOwnershipError(ErrorCode::Conflict, [&] { owner.Begin(first, lease, "two"); });
    owner.FinishCancelledPreparation("one");
    owner.Begin(first, lease, "two");
    bool committed = false;
    owner.Commit(first, lease, "two", version, [&] { committed = true; }, "done");
    check(committed && owner.Status(first, "two").state == RequestState::Committed,
          "Commit was not retained.");
    owner.Submit(first, lease, "three", "third", version);
    owner.Begin(first, lease, "three");
    expectOwnershipError(ErrorCode::Stale, [&] {
        owner.Commit(first, lease, "three", DocumentVersion{"document", 4, 5},
                     [&] { throw std::runtime_error("Stale commit ran."); }, "");
    });
    owner.Submit(first, lease, "four", "fourth", version);
    const auto disconnectStop = owner.Begin(first, lease, "four");
    bool callbackAfterRevocation = false;
    std::stop_callback stopCallback(disconnectStop, [&] {
        callbackAfterRevocation = !owner.IsWriterActive();
    });
    owner.Disconnect(first);
    check(disconnectStop.stop_requested() && callbackAfterRevocation,
          "Disconnect did not signal preparation after revoking authority.");
    expectOwnershipError(ErrorCode::Authorization, [&] {
        owner.Commit(first, lease, "four", version, [] {}, "");
    });
    check(owner.Status(second, "two").result == "done" &&
          owner.Status(second, "four").state == RequestState::Cancelled,
          "Disconnect did not preserve request outcomes.");
    const auto nextLease = owner.AcquireWriter(second, "document");
    check(owner.Submit(second, nextLease, "two", "second", version).state ==
              RequestState::Committed,
          "Committed request was not reconciled after reconnect.");
    owner.Submit(second, nextLease, "five", "fifth", version);
    expectOwnershipError(ErrorCode::Conflict, [&] { owner.Begin(second, nextLease, "five"); });
    owner.FinishCancelledPreparation("four");
    owner.Begin(second, nextLease, "five");
    owner.Fail(second, nextLease, "five", "failed");
    owner.Submit(second, nextLease, "six", "sixth", version);
    owner.Begin(second, nextLease, "six");
    expectFailure([&] {
        owner.Commit(second, nextLease, "six", version,
                     [] { throw std::runtime_error("Commit failed."); }, "");
    });
    check(owner.Status(second, "six").state == RequestState::Indeterminate,
          "A throwing commit was reported as a definite failure.");
    owner.ReleaseWriter(second, nextLease);
    check(!owner.IsWriterActive(), "Writer was not released.");

    const auto shutdownFirst = owner.Authenticate(credential, "client", 1, 1);
    const auto shutdownLease = owner.AcquireWriter(shutdownFirst, "document");
    owner.Submit(shutdownFirst, shutdownLease, "shutdown-work", "request", version);
    const auto shutdownStop = owner.Begin(shutdownFirst, shutdownLease, "shutdown-work");
    owner.DisconnectAll();
    check(shutdownStop.stop_requested(), "Host shutdown did not signal native preparation.");
    check(!owner.IsWriterActive(), "Host shutdown did not revoke the writer lease.");
}

void testOwnershipLimitsAndRace() {
    using namespace automation;
    const auto credential = GenerateCredential();
    const DocumentVersion version{"document", 0, 0};
    Ownership owner(credential, "client", Permission::Writer, "document");
    const auto session = owner.Authenticate(credential, "client", 1, 1);
    const auto lease = owner.AcquireWriter(session, "document");
    for (std::size_t i = 0; i < maxQueuedFrames; ++i) {
        owner.Submit(session, lease, std::to_string(i), "request", version);
    }
    expectOwnershipError(ErrorCode::Limit, [&] {
        owner.Submit(session, lease, "overflow", "request", version);
    });
    owner.Begin(session, lease, "0");
    std::promise<void> commitStarted;
    std::promise<void> releaseCommit;
    auto release = releaseCommit.get_future();
    std::thread commitThread([&] {
        owner.Commit(session, lease, "0", version, [&] {
            commitStarted.set_value();
            release.wait();
        }, "committed");
    });
    commitStarted.get_future().wait();
    std::promise<void> disconnectStarted;
    auto disconnect = std::async(std::launch::async, [&] {
        disconnectStarted.set_value();
        owner.Disconnect(session);
    });
    disconnectStarted.get_future().wait();
    const auto beforeRelease = disconnect.wait_for(std::chrono::milliseconds(20));
    releaseCommit.set_value();
    commitThread.join();
    disconnect.get();
    check(beforeRelease == std::future_status::timeout,
          "Disconnect did not serialize with an in-flight commit.");
    const auto reconnect = owner.Authenticate(credential, "client", 1, 1);
    check(owner.Status(reconnect, "0").state == RequestState::Committed &&
          owner.Status(reconnect, "1").state == RequestState::Cancelled,
          "Commit/disconnect outcomes were not retained.");
}

void testWorker() {
    using namespace automation;
    const auto credential = GenerateCredential();
    Ownership owner(credential, "client", Permission::Writer, "document");
    const auto session = owner.Authenticate(credential, "client", 1, 1);
    const auto lease = owner.AcquireWriter(session, "document");
    const DocumentVersion version{"document", 3, 5};
    Worker worker(owner);
    int value = 0;
    const auto ownerThread = std::this_thread::get_id();
    const auto submit = [&](const char* id) {
        owner.Submit(session, lease, id, id, version);
    };
    auto await = [&](const DocumentVersion& current) {
        std::optional<RequestStatus> status;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!(status = worker.Poll(current))) {
            if (std::chrono::steady_clock::now() >= deadline) {
                throw std::runtime_error("Worker did not complete.");
            }
            std::this_thread::yield();
        }
        return *status;
    };
    submit("success");
    worker.Start(session, lease, "success", [&](std::stop_token) {
        check(std::this_thread::get_id() != ownerThread, "Preparation ran on the owner thread.");
        return PreparedOperation{[&] {
            check(std::this_thread::get_id() == ownerThread, "Commit ran off the owner thread.");
            value = 4;
        }, "done"};
    });
    const auto completed = await(version);
    check(completed.state == RequestState::Committed && completed.result == "done" && value == 4,
          "Worker did not commit prepared result.");
    submit("stale");
    worker.Start(session, lease, "stale", [&](std::stop_token) {
        return PreparedOperation{[&] { value = 5; }, ""};
    });
    check(await({"document", 4, 5}).state == RequestState::Failed && value == 4,
          "Stale worker was committed.");
    submit("failure");
    worker.Start(session, lease, "failure", [](std::stop_token) -> PreparedOperation {
        throw std::runtime_error("Preparation error.");
    });
    check(await(version).state == RequestState::Failed && value == 4,
          "Preparation error was not retained.");
    submit("commit-error");
    worker.Start(session, lease, "commit-error", [](std::stop_token) {
        return PreparedOperation{[] { throw std::runtime_error("Commit error."); }, ""};
    });
    bool commitFailed = false;
    const auto commitDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!commitFailed) {
        try {
            const auto outcome = worker.Poll(version);
            if (outcome) throw std::logic_error("Throwing commit returned a status.");
        } catch (const std::runtime_error& error) {
            check(std::string_view(error.what()) == "Commit error.", "Unexpected commit error.");
            commitFailed = true;
        }
        if (std::chrono::steady_clock::now() >= commitDeadline) {
            throw std::runtime_error("Throwing commit did not complete.");
        }
        std::this_thread::yield();
    }
    check(owner.Status(session, "commit-error").state == RequestState::Indeterminate,
          "Throwing commit did not retain an indeterminate outcome.");
    submit("cancel");
    std::promise<void> started;
    std::promise<void> release;
    auto barrier = release.get_future();
    worker.Start(session, lease, "cancel", [&](std::stop_token token) {
        started.set_value();
        barrier.wait();
        check(token.stop_requested(), "Worker was not signalled to stop.");
        return PreparedOperation{[&] { value = 6; }, ""};
    });
    started.get_future().wait();
    owner.Cancel(session, "cancel");
    check(!worker.Poll(version).has_value(), "Worker blocked or completed before release.");
    release.set_value();
    check(await(version).state == RequestState::Cancelled && value == 4,
          "Cancelled worker committed.");
    submit("disconnect");
    std::promise<void> disconnectedStarted;
    std::promise<void> releaseDisconnect;
    auto disconnectBarrier = releaseDisconnect.get_future();
    worker.Start(session, lease, "disconnect", [&](std::stop_token token) {
        disconnectedStarted.set_value();
        disconnectBarrier.wait();
        check(token.stop_requested(), "Disconnect did not signal the worker.");
        return PreparedOperation{[&] { value = 7; }, ""};
    });
    disconnectedStarted.get_future().wait();
    owner.Disconnect(session);
    releaseDisconnect.set_value();
    check(await(version).state == RequestState::Cancelled && value == 4,
          "Disconnected worker committed.");
}

void testGatedWorker() {
    using namespace automation;
    const auto credential = GenerateCredential();
    Ownership owner(credential, "client", Permission::Writer, "document");
    const auto session = owner.Authenticate(credential, "client", 1, 1);
    const auto lease = owner.AcquireWriter(session, "document");
    const DocumentVersion version{"document", 3, 5};
    bool available = false;
    bool gated = false;
    int captured = 0;
    int committed = 0;
    GatedWorker worker(owner, [&] {
        if (!available) return false;
        check(!gated, "Gate was already held.");
        gated = true;
        return true;
    }, [&] {
        check(gated, "Gate was not held.");
        gated = false;
    });
    const auto submit = [&](const char* id) { owner.Submit(session, lease, id, id, version); };
    const auto await = [&] {
        std::optional<RequestStatus> result;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!(result = worker.Poll(version))) {
            check(std::chrono::steady_clock::now() < deadline, "Gated worker did not finish.");
            std::this_thread::yield();
        }
        return *result;
    };

    submit("success");
    const auto capture = [&]() -> Worker::Preparation {
        check(gated, "Inputs were captured without the gate.");
        ++captured;
        return [&](std::stop_token) {
            return PreparedOperation{[&] {
                check(gated, "Commit ran without the gate.");
                ++committed;
            }, "done"};
        };
    };
    check(!worker.Start(session, lease, "success", capture) && captured == 0 &&
              owner.Status(session, "success").state == RequestState::Queued,
          "Unavailable gate admitted or changed the request.");
    available = true;
    check(worker.Start(session, lease, "success", capture) && gated,
          "Gate was not held after starting.");
    check(await().state == RequestState::Committed && !gated && captured == 1 && committed == 1,
          "Successful worker did not commit and release the gate.");

    submit("capture-failure");
    expectFailure([&] {
        worker.Start(session, lease, "capture-failure", []() -> Worker::Preparation {
            throw std::runtime_error("Capture failed.");
        });
    });
    check(!gated && owner.Status(session, "capture-failure").state == RequestState::Queued,
          "Capture failure did not restore the gate.");
    owner.Cancel(session, "capture-failure");

    submit("cancel");
    std::promise<void> started;
    std::promise<void> unblock;
    auto barrier = unblock.get_future();
    check(worker.Start(session, lease, "cancel", [&]() -> Worker::Preparation {
        return [&](std::stop_token token) {
            started.set_value();
            barrier.wait();
            check(token.stop_requested(), "Cancellation was not delivered.");
            return PreparedOperation{[&] { ++committed; }, ""};
        };
    }), "Cancelled test did not start.");
    started.get_future().wait();
    owner.Cancel(session, "cancel");
    check(!worker.Poll(version) && gated, "Gate released before cancelled preparation stopped.");
    unblock.set_value();
    check(await().state == RequestState::Cancelled && !gated && committed == 1,
          "Cancelled preparation committed or retained the gate.");

    submit("commit-error");
    check(worker.Start(session, lease, "commit-error", []() -> Worker::Preparation {
        return [](std::stop_token) {
            return PreparedOperation{[] { throw std::runtime_error("Commit error."); }, ""};
        };
    }), "Throwing commit test did not start.");
    bool failed = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!failed) {
        try { worker.Poll(version); }
        catch (const std::runtime_error&) { failed = true; }
        check(std::chrono::steady_clock::now() < deadline, "Throwing commit did not finish.");
        std::this_thread::yield();
    }
    check(!gated && owner.Status(session, "commit-error").state == RequestState::Indeterminate,
          "Throwing commit did not release the gate or retain its outcome.");
}

} // namespace

int main() {
    try {
        testFraming();
        testMemoryBudget();
        testUnixTransport();
        testOwnership();
        testOwnershipLimitsAndRace();
        testWorker();
        testGatedWorker();
        std::cout << "Automation transport tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Automation transport test failed: " << error.what() << '\n';
        return 1;
    }
}
