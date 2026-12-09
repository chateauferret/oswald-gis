#pragma once

#include "CameraController.hpp"
#include "UIManager.hpp"

#include <utility>

inline std::pair<double, double> RouteScroll(UIManager* ui, CameraController& camera,
                                             double x, double y, bool shift, bool ctrl,
                                             bool alt, bool captured) {
    if (ui != nullptr && !ctrl && !alt) {
        if (x != 0.0 && ui->HandleBrushParameterScroll(x, captured)) x = 0.0;
        if (shift && y != 0.0 && ui->HandleBrushParameterScroll(y, captured)) y = 0.0;
    }
    if (x == 0.0 && y == 0.0) return {0.0, 0.0};
    if (ui != nullptr && ui->HandleBrushScroll(y, shift, ctrl, captured, alt)) return {0.0, 0.0};
    if (ui != nullptr && ui->HandleStampScroll(y, alt, captured)) return {0.0, 0.0};
    camera.HandleScroll(y, captured);
    return {x, y};
}
