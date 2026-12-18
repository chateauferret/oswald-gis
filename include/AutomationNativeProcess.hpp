#pragma once

#include "AutomationBudget.hpp"
#include "SphericalGrid.hpp"

#include <filesystem>
#include <functional>
#include <span>
#include <stop_token>

namespace automation {

enum class NativeOperation : std::uint32_t {
    ClearSelection, SelectByValue, Elevation, Fill, SelectByRadius
};

struct NativeSettings {
    NativeOperation operation = NativeOperation::ClearSelection;
    // Elevation: Replace/Minimum/Maximum = 0/1/2.
    // Fill: Replace/Raise/Lower/Minimum/Maximum = 0/1/2/3/4.
    std::uint32_t mode = 0;
    double value = 0;
    double maximum = 0;
    double feather = 0;
    double longitude = 0;
    double latitude = 0;
    double radius = 0;
};

struct NativeResult {
    // All reservations remain live until the result is committed or discarded.
    MemoryBudget::Reservation transferReservation;
    MemoryBudget::Reservation processReservation;
    std::vector<float> values;
    std::vector<std::uint8_t> validity;
    std::size_t attempts = 0;
};

enum class NativeStage : std::uint32_t {
    Starting, ReadingInput, RebuildingMesh, Preparing, WritingOutput,
    Retrying, ValidatingResult, Prepared
};

struct NativeProgress {
    NativeStage stage;
    std::size_t attempt;
    std::size_t memoryLimitBytes;
};

using NativeProgressReporter = std::function<void(const NativeProgress&)>;
const char* NativeStageName(NativeStage stage);
double NativeStageFraction(NativeStage stage);

// Blocking coordinator; run only off the editor thread. Each attempt execs a
// fresh process, with immutable input and a finite RLIMIT_AS. Allocation failure
// retries from scratch with a larger allowance, never beyond the shared budget.
NativeResult PrepareInNativeProcess(
    const std::filesystem::path& executable, const SphericalGridSnapshot& snapshot,
    std::span<const std::uint8_t> validity, const NativeSettings& settings,
    MemoryBudget& budget, std::stop_token stop = {}, NativeProgressReporter progress = {});

// Entry point for the dedicated executable; no editor model or GL context.
int RunNativePreparationChild();

} // namespace automation
