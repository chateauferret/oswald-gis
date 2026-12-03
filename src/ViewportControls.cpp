#include "ViewportControls.hpp"
#include "CameraController.hpp"

#include <imgui.h>

void RenderViewportControls(CameraController* camera, bool& wireframeEnabled,
                            bool& graticuleEnabled) {
    if (camera == nullptr) return;

    ImGui::SetNextWindowPos(ImVec2(14.0F, 28.0F), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.75F);
    ImGui::Begin("Viewport Controls", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);

    if (ImGui::Button("Reset")) {
        camera->Reset();
    }
    ImGui::SameLine();

    bool spinEnabled = camera->IsAutoSpinEnabled();
    if (ImGui::Checkbox("Spin", &spinEnabled)) {
        camera->SetAutoSpin(spinEnabled);
    }
    ImGui::SameLine();

    if (ImGui::Checkbox("Wireframe", &wireframeEnabled)) {
        // The checkbox writes the shared state directly.
    }
    ImGui::SameLine();

    if (ImGui::Checkbox("Graticule", &graticuleEnabled)) {
        // The checkbox writes the shared state directly.
    }

    ImGui::End();
}
