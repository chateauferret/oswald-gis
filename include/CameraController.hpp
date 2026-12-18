#pragma once

#include <glm/glm.hpp>

enum class ViewProjection { Orthographic, Equirectangular };

class CameraController {
public:
    void HandleMouseButton(bool pressed, double cursorX, double cursorY, double time,
                           int viewportWidth, int viewportHeight, bool captureMouse,
                           bool allowRecentering = true, bool allowDragging = true);
    void HandleCursorPosition(double cursorX, double cursorY, bool buttonDown,
                              bool captureMouse);
    void HandleScroll(double yOffset, bool captureMouse);
    void Update(float deltaSeconds);
    void Reset();
    void SetAutoSpin(bool enabled);
    bool IsAutoSpinEnabled() const { return autoSpin_; }
    void SetSpinRate(float degreesPerSecond);
    float GetSpinRate() const { return spinRate_; }
    void SetProjection(ViewProjection projection);
    ViewProjection GetProjection() const { return projection_; }
    double GetMapCenterLongitude() const { return mapCenterLongitude_; }
    double GetMapCenterLatitude() const { return mapCenterLatitude_; }
    // Geographic longitude and latitude in degrees, matching raster coordinates.
    glm::dvec2 GetCenterGeolocation() const;

    glm::mat4 GetModelMatrix() const;
    float GetZoom() const { return zoom_; }
    float GetYaw() const { return yaw_; }
    float GetPitch() const { return pitch_; }

private:
    bool Recenter(double cursorX, double cursorY, int viewportWidth, int viewportHeight);

    float yaw_ = 0.0F;
    float pitch_ = 0.0F;
    float zoom_ = 1.0F;
    float spinRate_ = 16.0F;
    bool autoSpin_ = false;
    ViewProjection projection_ = ViewProjection::Orthographic;
    double mapCenterLongitude_ = 0.0;
    double mapCenterLatitude_ = 0.0;
    int viewportWidth_ = 0;
    int viewportHeight_ = 0;
    double lastCursorX_ = 0.0;
    double lastCursorY_ = 0.0;
    double lastClickX_ = 0.0;
    double lastClickY_ = 0.0;
    double lastClickTime_ = -1.0;
    bool dragging_ = false;
};