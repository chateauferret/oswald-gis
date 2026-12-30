#include "PlanetDialog.hpp"
#include "GlobeRenderer.hpp"
#include "UndoStack.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <utility>
#include <vector>

void PlanetDialog::Open(const SphericalGrid& grid) {
    newProjectResult_.reset();
    pendingMetadata_ = grid.GetMetadata();
    pendingPlanetRadius_ = grid.GetSnapshot()->GetOptions().planetRadius;
    pendingPointCount_ = static_cast<int>(grid.GetSnapshot()->GetOptions().pointCount);
    pendingRelaxationIterations_ = static_cast<int>(
        grid.GetSnapshot()->GetOptions().relaxationIterations);
    pendingSemiMajorAxis_ = grid.GetSnapshot()->GetOptions().semiMajorAxis;
    pendingEccentricity_ = grid.GetSnapshot()->GetOptions().eccentricity;
    pendingInclination_ = grid.GetSnapshot()->GetOptions().inclination;
    pendingLongitudeAscendingNode_ = grid.GetSnapshot()->GetOptions().longitudeAscendingNode;
    pendingArgumentPeriapsis_ = grid.GetSnapshot()->GetOptions().argumentPeriapsis;
    pendingMeanAnomaly_ = grid.GetSnapshot()->GetOptions().meanAnomaly;
    error_.clear();
    open_ = true;
}

void PlanetDialog::OpenNewProject(const GridOptions& options) {
    initialOptions_ = options;
    pendingMetadata_ = {};
    pendingPlanetRadius_ = options.planetRadius;
    pendingPointCount_ = static_cast<int>(options.pointCount);
    pendingRelaxationIterations_ = static_cast<int>(options.relaxationIterations);
    pendingSemiMajorAxis_ = options.semiMajorAxis;
    pendingEccentricity_ = options.eccentricity;
    pendingInclination_ = options.inclination;
    pendingLongitudeAscendingNode_ = options.longitudeAscendingNode;
    pendingArgumentPeriapsis_ = options.argumentPeriapsis;
    pendingMeanAnomaly_ = options.meanAnomaly;
    newProjectResult_.reset();
    error_.clear();
    open_ = true;
}

bool PlanetDialog::Render(SphericalGrid& grid, GlobeRenderer& renderer, UndoStack& history,
                          const std::filesystem::path& colorMapDirectory,
                          std::function<bool(const PlanetApplyRequest&)> apply) {
    (void)renderer;
    bool cancelled = false;
    return RenderDialog(&grid, &history, colorMapDirectory, std::move(apply), cancelled);
}

std::optional<PlanetApplyRequest> PlanetDialog::RenderNewProject(
    const std::filesystem::path& colorMapDirectory, bool& cancelled) {
    cancelled = false;
    RenderDialog(nullptr, nullptr, colorMapDirectory,
        [this](const PlanetApplyRequest& request) {
            newProjectResult_ = request;
            return true;
        }, cancelled);
    return std::exchange(newProjectResult_, std::nullopt);
}

bool PlanetDialog::RenderDialog(SphericalGrid* grid, UndoStack* history,
                                const std::filesystem::path& colorMapDirectory,
                                std::function<bool(const PlanetApplyRequest&)> apply,
                                bool& cancelled) {
    if (open_) {
        ImGui::OpenPopup("Planet");
        open_ = false;
    }

    ImGui::SetNextWindowSize(ImVec2(540, 360), ImGuiCond_FirstUseEver);
    if (!ImGui::BeginPopupModal("Planet", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return false;
    }

    if (ImGui::BeginTabBar("PlanetTabs")) {
        if (ImGui::BeginTabItem("Geometry")) {
            ImGui::InputDouble("Planet radius (km)", &pendingPlanetRadius_, 0.0, 0.0, "%.6g");
            ImGui::SliderInt("Point Count (N)", &pendingPointCount_,
                             static_cast<int>(GridOptions::minimumPointCount),
                             static_cast<int>(GridOptions::maximumPointCount),
                             "%d", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderInt("Relaxation Passes (Lloyd)", &pendingRelaxationIterations_, 0, 20);
            ImGui::TextWrapped("Relaxation evens out Poisson-distributed sites towards more regular Voronoi cells.");
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 480.0F);
            ImGui::TextWrapped("Changing point count or relaxation passes regenerates the grid while preserving existing terrain layers and selection. Changing radius alone leaves the grid intact.");
            ImGui::PopTextWrapPos();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Metadata")) {
            ImGui::InputTextMultiline("Description", &pendingMetadata_.description, ImVec2(380, 150));
            ImGui::InputText("Author", &pendingMetadata_.author);
            std::string date = grid == nullptr || grid->GetMetadata().savedAt.empty()
                ? "Not yet saved" : grid->GetMetadata().savedAt;
            ImGui::InputText("Date (UTC)", &date, ImGuiInputTextFlags_ReadOnly);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Colourmaps")) {
            std::vector<std::string> maps;
            if (!colorMapDirectory.empty()) {
                try {
                    for (const auto& entry : std::filesystem::directory_iterator(colorMapDirectory)) {
                        if (entry.is_regular_file() && entry.path().extension() == ".map") {
                            maps.push_back(entry.path().filename().string());
                        }
                    }
                    std::sort(maps.begin(), maps.end());
                } catch (const std::exception& error) {
                    error_ = error.what();
                }
            }

            if (maps.empty()) {
                ImGui::TextDisabled("No density colour maps available");
            } else if (ImGui::BeginCombo("Density map", densityColorMapName_.c_str())) {
                for (const auto& name : maps) {
                    if (ImGui::Selectable(name.c_str(), densityColorMapName_ == name)) {
                        densityColorMapName_ = name;
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Astronomical")) {
            ImGui::Text("Orbit Geometry Controls");
            // Add orbit geometry controls here
            ImGui::InputDouble("Semi-major axis (km)", &pendingSemiMajorAxis_, 0.0, 0.0, "%.6g");
            ImGui::InputDouble("Eccentricity", &pendingEccentricity_, 0.0, 0.0, "%.6g");
            ImGui::InputDouble("Inclination (degrees)", &pendingInclination_, 0.0, 0.0, "%.6g");
            ImGui::InputDouble("Longitude of ascending node (degrees)", &pendingLongitudeAscendingNode_, 0.0, 0.0, "%.6g");
            ImGui::InputDouble("Argument of periapsis (degrees)", &pendingArgumentPeriapsis_, 0.0, 0.0, "%.6g");
            ImGui::InputDouble("Mean anomaly at epoch (degrees)", &pendingMeanAnomaly_, 0.0, 0.0, "%.6g");
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    const auto current = grid == nullptr ? initialOptions_ : grid->GetSnapshot()->GetOptions();
    const bool pointCountChanged = static_cast<std::size_t>(pendingPointCount_) != current.pointCount;
    const bool relaxationChanged = static_cast<std::uint32_t>(pendingRelaxationIterations_) != current.relaxationIterations;
    const bool samplingChanged = pointCountChanged || relaxationChanged;

    if (samplingChanged && history != nullptr && history->Size() != 0) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.72F, 0.32F, 1.0F));
        ImGui::TextWrapped("Warning: Regenerating the grid will clear all undo and redo history.");
        ImGui::PopStyleColor();
    }

    if (!error_.empty()) ImGui::TextWrapped("%s", error_.c_str());

    if (ImGui::Button("Apply")) {
        try {
            if (!std::isfinite(pendingPlanetRadius_) || pendingPlanetRadius_ <= 0.0)
                throw std::invalid_argument("Planet radius must be finite and positive.");
            if (pointCountChanged &&
                (pendingPointCount_ < static_cast<int>(GridOptions::minimumPointCount) ||
                 pendingPointCount_ > static_cast<int>(GridOptions::maximumPointCount)))
                throw std::invalid_argument("Point count must be between 100,000 and 10,000,000.");

            PlanetApplyRequest request;
            request.options = current;
            request.options.planetRadius = pendingPlanetRadius_;
            request.options.pointCount = static_cast<std::size_t>(pendingPointCount_);
            request.options.relaxationIterations =
                static_cast<std::uint32_t>(pendingRelaxationIterations_);
            request.metadata = pendingMetadata_;
            request.densityColorMap = densityColorMapName_;

            // Store astronomical parameters
            request.semiMajorAxis = pendingSemiMajorAxis_;
            request.eccentricity = pendingEccentricity_;
            request.inclination = pendingInclination_;
            request.longitudeAscendingNode = pendingLongitudeAscendingNode_;
            request.argumentPeriapsis = pendingArgumentPeriapsis_;
            request.meanAnomaly = pendingMeanAnomaly_;

            // Validate astronomical parameters
            if (request.semiMajorAxis <= 0.0)
                throw std::invalid_argument("Semi-major axis must be positive.");
            if (request.eccentricity < 0.0 || request.eccentricity >= 1.0)
                throw std::invalid_argument("Eccentricity must be in the range [0, 1).");
            if (request.inclination < -180.0 || request.inclination > 180.0)
                throw std::invalid_argument("Inclination must be in the range [-180, 180] degrees.");
            if (request.longitudeAscendingNode < -180.0 || request.longitudeAscendingNode > 180.0)
                throw std::invalid_argument("Longitude of ascending node must be in the range [-180, 180] degrees.");
            if (request.argumentPeriapsis < -180.0 || request.argumentPeriapsis > 180.0)
                throw std::invalid_argument("Argument of periapsis must be in the range [-180, 180] degrees.");
            if (request.meanAnomaly < -180.0 || request.meanAnomaly > 180.0)
                throw std::invalid_argument("Mean anomaly at epoch must be in the range [-180, 180] degrees.");

            if (apply(request)) {
                if (grid != nullptr) {
                    auto metadata = grid->GetMetadata();
                    metadata.description = pendingMetadata_.description;
                    metadata.author = pendingMetadata_.author;
                    grid->SetMetadata(std::move(metadata));
                }
                ImGui::CloseCurrentPopup();
            }
        } catch (const std::exception& caught) {
            error_ = caught.what();
        }
    }

    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        cancelled = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    return true;
}
