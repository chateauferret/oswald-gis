#include "PlanetDialog.hpp"
#include "GlobeRenderer.hpp"
#include "UndoStack.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <vector>

void PlanetDialog::Open(const SphericalGrid& grid) {
    pendingMetadata_ = grid.GetMetadata();
    pendingPlanetRadius_ = grid.GetSnapshot()->GetOptions().planetRadius;
    pendingPointCount_ = static_cast<int>(grid.GetSnapshot()->GetOptions().pointCount);
    pendingRelaxationIterations_ = static_cast<int>(
        grid.GetSnapshot()->GetOptions().relaxationIterations);
    error_.clear();
    open_ = true;
}

bool PlanetDialog::Render(SphericalGrid& grid, GlobeRenderer& renderer, UndoStack& history,
                          const std::filesystem::path& colorMapDirectory,
                          std::function<bool(const PlanetApplyRequest&)> apply) {
    (void)renderer;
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
            std::string date = grid.GetMetadata().savedAt.empty()
                ? "Not yet saved" : grid.GetMetadata().savedAt;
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

        ImGui::EndTabBar();
    }

    const auto current = grid.GetSnapshot()->GetOptions();
    const bool pointCountChanged = static_cast<std::size_t>(pendingPointCount_) != current.pointCount;
    const bool relaxationChanged = static_cast<std::uint32_t>(pendingRelaxationIterations_) != current.relaxationIterations;
    const bool samplingChanged = pointCountChanged || relaxationChanged;

    if (samplingChanged && history.Size() != 0) {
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

            if (apply(request)) {
                auto metadata = grid.GetMetadata();
                metadata.description = pendingMetadata_.description;
                metadata.author = pendingMetadata_.author;
                grid.SetMetadata(std::move(metadata));
                ImGui::CloseCurrentPopup();
            }
        } catch (const std::exception& caught) {
            error_ = caught.what();
        }
    }

    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    return true;
}
