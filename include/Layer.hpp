#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class ProjectFile;

enum class LayerType {
    Raster,
    Vector
};

enum class LayerBlendMode {
    Overlay,
    Add,
    Subtract,
    Multiply,
    Minimum,
    Maximum,
    Custom
};

float BlendElevations(float lower, float upper, LayerBlendMode mode);

enum class LayerDataType {
    Float32
};

struct LayerIdentity {
    std::string value;
    std::uint64_t number = 0;
};

class Layer {
public:
    Layer(std::string name, std::string description, LayerType type,
          LayerBlendMode blendMode, std::string colorMap, LayerDataType dataType);
    virtual ~Layer() = default;

    Layer(const Layer&) = delete;
    Layer& operator=(const Layer&) = delete;
    Layer(Layer&&) = delete;
    Layer& operator=(Layer&&) = delete;

    std::string_view GetName() const { return name_; }
    void SetName(std::string name);
    std::string_view GetDescription() const { return description_; }
    void SetDescription(std::string description);
    LayerType GetType() const { return type_; }
    LayerBlendMode GetBlendMode() const { return blendMode_; }
    void SetBlendMode(LayerBlendMode blendMode);
    float GetOpacity() const { return opacity_; }
    void SetOpacity(float opacity);
    std::string_view GetColorMap() const { return colorMap_; }
    void SetColorMap(std::string colorMap);
    std::string_view GetSelectionColorMap() const { return selectionColorMap_; }
    void SetSelectionColorMap(std::string colorMap);
    LayerDataType GetDataType() const { return dataType_; }
    bool IsVisible() const { return visible_; }
    void SetVisible(bool visible);
    const std::shared_ptr<const LayerIdentity>& GetIdentity() const { return identity_; }

    virtual std::size_t GetValueCount() const = 0;

protected:
    void NotifyDocumentChange();

private:
    friend class SphericalGrid;
    friend class ProjectFile;
    std::uint64_t* documentRevision_ = nullptr;
    std::shared_ptr<const LayerIdentity> identity_ = std::make_shared<LayerIdentity>();
    std::string name_;
    std::string description_;
    LayerType type_;
    LayerBlendMode blendMode_;
    float opacity_ = 1.0F;
    std::string colorMap_;
    std::string selectionColorMap_;
    LayerDataType dataType_;
    bool visible_ = true;
};

class RasterLayer : public Layer {
public:
    RasterLayer(std::string name, std::string description, std::string colorMap,
                std::vector<float> values = {});

    std::span<const float> GetValues() const { return values_; }
    std::span<const std::uint8_t> GetValidity() const { return validity_; }
    bool HasData(std::size_t index) const;
    bool HasAnyData() const { return validCount_ != 0; }
    bool HasAllData() const { return validCount_ == validity_.size(); }
    void SetValidity(std::span<const std::uint8_t> validity);
    std::size_t GetValueCount() const override { return values_.size(); }
    std::uint64_t GetValuesRevision() const { return valuesRevision_; }
    std::uint64_t GetValidityRevision() const { return validityRevision_; }

protected:
    void SetValues(std::span<const float> values);

private:
    friend class SphericalGrid;
    std::vector<float> values_;
    std::vector<std::uint8_t> validity_;
    std::size_t validCount_ = 0;
    std::uint64_t valuesRevision_ = 0;
    std::uint64_t validityRevision_ = 0;
};

class ElevationLayer final : public RasterLayer {
public:
    ElevationLayer();
    ElevationLayer(std::string name, std::string colorMap,
                   std::string selectionColorMap, std::vector<float> values = {});

private:
    friend class SphericalGrid;
    void SetElevations(std::span<const float> elevations);
};
