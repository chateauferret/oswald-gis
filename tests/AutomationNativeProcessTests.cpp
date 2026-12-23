#include "AutomationNativeProcess.hpp"
#include "ApplicationConfig.hpp"
#include "BrushScriptFile.hpp"
#include "OperationsService.hpp"

#include <iostream>
#include <chrono>
#include <fstream>
#include <future>
#include <stdexcept>
#include <thread>

namespace {

using namespace automation;
constexpr std::size_t mib = 1024 * 1024;

class ResourceFixture {
public:
    ResourceFixture()
        : directory_(std::filesystem::temp_directory_path() /
                     ("oswald-native-resources-" + std::to_string(
                         std::chrono::steady_clock::now().time_since_epoch().count()))) {
        std::filesystem::create_directories(directory_ / "brushes");
        std::ofstream script(directory_ / "brushes/elevation.toml");
        script << "name = 'Custom Elevation'\n"
                  "application = 'elevation'\n"
                  "output = 'elevation'\n"
                  "script = 'Elevation + 3'\n"
                  "[[parameter]]\n"
                  "name = 'Operation'\n"
                  "type = 'choice'\n"
                  "choices = ['Replace', 'Minimum', 'Maximum']\n"
                  "default = 'Replace'\n"
                  "[[parameter]]\n"
                  "name = 'Elevation'\n"
                  "type = 'float'\n"
                  "control = 'slider'\n"
                  "min = -32767\n"
                  "max = 32767\n"
                  "default = 0\n";
        if (!script) throw std::runtime_error("Could not write custom brush.");
    }
    ~ResourceFixture() {
        std::error_code error;
        std::filesystem::remove(directory_ / "brushes/elevation.toml", error);
        std::filesystem::remove(directory_ / "brushes", error);
        std::filesystem::remove(directory_, error);
    }
    const std::filesystem::path& Directory() const { return directory_; }
private:
    std::filesystem::path directory_;
};

void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

template<class Function>
void expectFailure(Function function) {
    bool failed = false;
    try { function(); }
    catch (const std::exception&) { failed = true; }
    check(failed, "Expected explicit native preparation failure.");
}

void testOperations() {
    auto original = std::make_shared<SphericalGridSnapshot>(GridOptions{1000, 0.0, 42});
    std::vector<float> elevations(1000);
    std::vector<float> weights(1000);
    std::vector<std::uint8_t> validity(1000, 1);
    for (std::size_t i = 0; i < elevations.size(); ++i) {
        elevations[i] = static_cast<float>(i) - 500;
        weights[i] = static_cast<float>(i % 5) / 4;
        if (i % 7 == 0) validity[i] = 0;
    }
    auto snapshot = std::make_shared<SphericalGridSnapshot>(*original, elevations, weights, true);
    MemoryBudget budget(1024 * mib);
    const auto selectionInput = [&] {
        return SelectionOperationInput{budget.Reserve(0), snapshot, validity, {}, {}, 0, 0};
    };
    const auto terrainInput = [&] {
        return TerrainOperationInput{budget.Reserve(0), snapshot, validity, {}, {}, 0, 0};
    };
    for (const auto operation : {NativeOperation::ClearSelection, NativeOperation::SelectByValue}) {
        NativeSettings settings{operation, 0, -100, 100, 50};
        auto expected = operation == NativeOperation::ClearSelection
            ? OperationsService::PrepareClearSelection(selectionInput())
            : OperationsService::PrepareSelectionByValue(selectionInput(), -100, 100, 50);
        {
            auto result = PrepareInNativeProcess(OSWALD_NATIVE_WORKER, *snapshot, validity, settings, budget);
            check(result.values == expected.after, "Native selection differs from native service.");
            check(budget.Reserved() > 0, "Process result did not retain reservations.");
        }
        check(budget.Reserved() == 0, "Native selection leaked its reservation.");
    }
    for (std::uint32_t mode = 0; mode < 5; ++mode) {
        FillFilter filter;
        filter.SetSettings({static_cast<FillOperation>(mode), 100});
        auto expected = OperationsService::PrepareTerrainFill(terrainInput(), filter);
        {
            auto result = PrepareInNativeProcess(OSWALD_NATIVE_WORKER, *snapshot, validity,
                {NativeOperation::Fill, mode, 100}, budget);
            check(result.values == expected.after && result.validity == expected.afterValidity,
                  "Native filter differs from native service.");
        }
        check(budget.Reserved() == 0, "Native filter leaked its reservation.");
    }
    const auto definition = BrushScriptFile::Load(
        ApplicationResourcesDirectory() / "brushes/elevation.toml");
    for (std::uint32_t mode = 0; mode < 3; ++mode) {
        ScriptedBrushTool brush;
        brush.SetScript(definition.script, definition.parameters);
        brush.GetSettings().application = definition.application;
        if (definition.output) brush.GetSettings().output = *definition.output;
        constexpr const char* names[] = {"Replace", "Minimum", "Maximum"};
        for (std::size_t i = 0; i < definition.parameters.size(); ++i) {
            if (definition.parameters[i].name == "Operation") brush.SetParameterValue(i, std::string(names[mode]));
            if (definition.parameters[i].name == "Elevation") brush.SetParameterValue(i, 100.0);
        }
        auto expected = OperationsService::PrepareTerrainBrush(terrainInput(), brush, {});
        {
            auto result = PrepareInNativeProcess(OSWALD_NATIVE_WORKER, *snapshot, validity,
                {NativeOperation::Elevation, mode, 100}, budget);
            check(result.values == expected.after && result.validity == expected.afterValidity,
                  "Native scripted brush differs from native service.");
        }
        check(budget.Reserved() == 0, "Native brush leaked its reservation.");
    }
    expectFailure([&] {
        (void)PrepareInNativeProcess("/no/such/oswald-worker", *snapshot, validity, {}, budget);
    });
    expectFailure([&] {
        (void)PrepareInNativeProcess("/bin/false", *snapshot, validity, {}, budget);
    });
    std::stop_source cancelled;
    cancelled.request_stop();
    expectFailure([&] {
        (void)PrepareInNativeProcess(OSWALD_NATIVE_WORKER, *snapshot, validity, {}, budget,
                                    cancelled.get_token());
    });
    check(budget.Reserved() == 0, "Native failure leaked a reservation.");
    MemoryBudget small(1);
    expectFailure([&] {
        (void)PrepareInNativeProcess(OSWALD_NATIVE_WORKER, *snapshot, validity, {}, small);
    });
    check(small.Reserved() == 0, "Rejected transfer retained memory.");
}

void testGrowth() {
    SphericalGridSnapshot snapshot(GridOptions{100000, 0.0, 42});
    MemoryBudget budget(1024 * mib);
    {
        std::vector<NativeProgress> progress;
        auto result = PrepareInNativeProcess(OSWALD_NATIVE_WORKER, snapshot, {},
            {NativeOperation::Elevation, 0, 123}, budget, {},
            [&](const NativeProgress& event) { progress.push_back(event); });
        check(result.attempts > 1, "Large operation did not exercise automatic budget growth.");
        check(!progress.empty() && progress.front().stage == NativeStage::Starting &&
              progress.back().stage == NativeStage::Prepared &&
              progress.back().attempt == result.attempts,
              "Preparation did not report its initial and final milestones.");
        std::size_t retries = 0;
        std::size_t attempt = 0;
        std::size_t limit = 0;
        double fraction = 0;
        bool retrying = false;
        for (const auto& event : progress) {
            check(event.memoryLimitBytes > 0 && event.memoryLimitBytes <= 1024 * mib,
                  "Progress reported an invalid memory grant.");
            const auto current = NativeStageFraction(event.stage);
            if (event.stage == NativeStage::Starting) {
                check(event.attempt == attempt + 1 &&
                      (attempt == 0 || (retrying && event.memoryLimitBytes > limit)),
                      "Retry progress did not advance attempt and memory grant.");
                attempt = event.attempt;
                limit = event.memoryLimitBytes;
                fraction = 0;
                retrying = false;
            } else if (event.stage == NativeStage::Retrying) {
                ++retries;
                retrying = true;
            } else {
                check(event.attempt == attempt && event.memoryLimitBytes == limit &&
                      current >= fraction, "Preparation progress regressed within an attempt.");
                fraction = current;
            }
            check(current >= 0 && current <= 1, "Progress fraction was outside [0,1].");
        }
        check(retries + 1 == result.attempts, "Missing allocation-retry progress events.");
        check(result.values.size() == snapshot.GetVertices().size() && result.values[0] == 126,
              "Grown preparation did not return the expected result.");
        MemoryBudget limited(32 * mib);
        expectFailure([&] {
            (void)PrepareInNativeProcess(OSWALD_NATIVE_WORKER, snapshot, {},
                {NativeOperation::Elevation, 0, 123}, limited);
        });
        check(limited.Reserved() == 0, "Failed budget growth retained reservations.");
    }
    check(budget.Reserved() == 0, "Completed budget growth retained reservations.");
    std::stop_source stop;
    auto running = std::async(std::launch::async, [&] {
        return PrepareInNativeProcess(OSWALD_NATIVE_WORKER, snapshot, {},
            {NativeOperation::Elevation, 0, 123}, budget, stop.get_token());
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (budget.Reserved() < 16 * mib && std::chrono::steady_clock::now() < deadline &&
           running.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    stop.request_stop();
    expectFailure([&] { (void)running.get(); });
    check(budget.Reserved() == 0, "Cancelled native process retained memory.");
}

} // namespace

int main() {
    try {
        const ResourceFixture resources;
        InitializeApplicationResourcesDirectory(resources.Directory());
        testOperations();
        testGrowth();
        std::cout << "Native preparation process tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Native preparation process test failed: " << error.what() << '\n';
        return 1;
    }
}
