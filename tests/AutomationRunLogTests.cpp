#include "AutomationRunLog.hpp"

#include <algorithm>
#include <deque>
#include <iostream>
#include <stdexcept>

namespace {
using automation::RunLog;

void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void testBoundaries() {
    RunLog log;
    check(log.Size() == 0 && log.Snapshot().empty(), "New log is not empty.");
    const std::string message(RunLog::maxRecordBytes - 1, 'a');
    const auto records = RunLog::maxBytes / RunLog::maxRecordBytes;
    for (std::size_t i = 0; i < records; ++i) log.Append(message);
    check(log.Size() == RunLog::maxBytes && log.EvictedRecords() == 0 &&
          log.TruncatedRecords() == 0, "Exact 1 MiB boundary was not retained.");
    log.Append("newest");
    const auto snapshot = log.Snapshot();
    check(log.Size() == RunLog::maxBytes - RunLog::maxRecordBytes + 7 &&
          log.EvictedRecords() == 1 && snapshot.ends_with("\nnewest\n") &&
          std::count(snapshot.begin(), snapshot.end(), '\n') == records,
          "Overflow did not evict exactly one complete oldest record.");
    log.Clear();
    check(log.Size() == 0 && log.EvictedRecords() == 0 &&
          log.TruncatedRecords() == 0 && log.Snapshot().empty(), "Log reset retained old state.");
    log.Append(std::string(RunLog::maxBytes * 2, 'x'));
    check(log.Size() == RunLog::maxRecordBytes && log.TruncatedRecords() == 1 &&
          log.Snapshot().ends_with(" [truncated]\n"), "Oversized diagnostic was not bounded/marked.");
    log.Clear();
    log.Append("line\nwith\rcontrols\t\x1b\xff");
    log.Append("");
    check(log.Snapshot() == "line?with?controls???\n\n",
          "Diagnostic text injected records or terminal controls.");
}

void testWrappedTail() {
    RunLog log;
    std::deque<std::string> expected;
    std::size_t size = 0;
    std::size_t evicted = 0;
    for (std::size_t i = 0; i < 20000; ++i) {
        std::string record = std::to_string(i) + " " + std::string(i % 450, 'z') + "\n";
        while (record.size() > RunLog::maxBytes - size) {
            size -= expected.front().size();
            expected.pop_front();
            ++evicted;
        }
        size += record.size();
        expected.push_back(record);
        log.Append(std::string_view(record).substr(0, record.size() - 1));
        check(log.Size() == size && log.Size() <= RunLog::maxBytes,
              "Run log exceeded its exact byte ceiling.");
    }
    std::string snapshot;
    for (const auto& record : expected) snapshot += record;
    check(log.Snapshot() == snapshot && log.EvictedRecords() == evicted &&
          log.TruncatedRecords() == 0, "Wrapped log lost ordering or retained a partial record.");
}
}

int main() {
    try {
        testBoundaries();
        testWrappedTail();
        std::cout << "Automation run log tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Automation run log test failed: " << error.what() << '\n';
        return 1;
    }
}
