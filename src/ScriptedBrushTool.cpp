#include "ScriptedBrushTool.hpp"
#include "Filter.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>

namespace {
class EmptyGaussianNeighbourhood final : public ScriptError {
public:
    EmptyGaussianNeighbourhood() : ScriptError("Gaussian neighbourhood has no data.") {}
};

// Capture script text/parameters cheaply on the UI thread; compile and bind a
// private engine only when the worker actually evaluates this dab.
struct CapturedScriptCache {
    std::once_flag compiled;
    std::shared_ptr<ScriptedBrushTool> tool;
};

class CapturedScriptedBrush final : public BrushTool {
public:
    CapturedScriptedBrush(std::string name, ScriptedBrushSettings settings, std::string source,
                         std::vector<ScriptParameter> parameters,
                         std::vector<ScriptParameterValue> values)
        : name_(std::move(name)), settings_(settings), source_(std::move(source)),
          parameters_(std::move(parameters)), values_(std::move(values)),
          cache_(std::make_shared<CapturedScriptCache>()) {}
    CapturedScriptedBrush(std::string name, ScriptedBrushSettings settings, std::string source,
                         std::vector<ScriptParameter> parameters,
                         std::vector<ScriptParameterValue> values,
                         std::shared_ptr<CapturedScriptCache> cache)
        : name_(std::move(name)), settings_(settings), source_(std::move(source)),
          parameters_(std::move(parameters)), values_(std::move(values)), cache_(std::move(cache)) {}
    std::unique_ptr<BrushTool> Clone() const override {
        return std::make_unique<CapturedScriptedBrush>(name_, settings_, source_, parameters_, values_, cache_);
    }
    std::string_view GetName() const override { return name_; }
    bool IsContinuous() const override { return settings_.continuous; }
    std::vector<std::size_t> Apply(const SphericalGridSnapshot& grid, glm::dvec3 center,
                                  std::vector<float>& elevations, const BrushSettings& settings,
                                  double elapsedSeconds) const override {
        std::call_once(cache_->compiled, [&] {
            cache_->tool = std::make_shared<ScriptedBrushTool>(name_);
            cache_->tool->SetScript(source_, parameters_, values_);
            cache_->tool->GetSettings() = settings_;
        });
        for (std::size_t i = 0; i < parameters_.size(); ++i) {
            cache_->tool->SetParameterValue(i, values_[i]);
        }
        return cache_->tool->Apply(grid, center, elevations, settings, elapsedSeconds);
    }
private:
    std::string name_;
    ScriptedBrushSettings settings_;
    std::string source_;
    std::vector<ScriptParameter> parameters_;
    std::vector<ScriptParameterValue> values_;
    std::shared_ptr<CapturedScriptCache> cache_;
};
}

void ScriptParameter::ValidateValue(const ScriptParameterValue& value) const {
    if (type == Type::Choice) {
        const auto* text = std::get_if<std::string>(&value);
        if (text != nullptr && std::find(choices.begin(), choices.end(), *text) != choices.end()) {
            return;
        }
    } else if (const auto* number = std::get_if<double>(&value)) {
        if (std::isfinite(*number) && *number >= minimum && *number <= maximum &&
            (type != Type::Integer || *number == std::floor(*number))) {
            return;
        }
    }
    throw std::invalid_argument("Parameter '" + name + "' has an invalid value.");
}

void ScriptParameter::Validate() const {
    if (type == Type::Choice) {
        if (choices.empty()) {
            throw std::invalid_argument("Parameter '" + name + "' needs choices.");
        }
        for (std::size_t i = 0; i < choices.size(); ++i) {
            if (std::find(choices.begin(), choices.begin() + i, choices[i]) != choices.begin() + i) {
                throw std::invalid_argument("Parameter '" + name + "' has duplicate choices.");
            }
        }
    } else {
        if (!std::isfinite(minimum) || !std::isfinite(maximum) || minimum >= maximum) {
            throw std::invalid_argument("Parameter '" + name + "' needs finite min < max.");
        }
        // Dear ImGui's double sliders require headroom for their range arithmetic.
        if (type == Type::Float && control == Control::Slider &&
            (minimum < -std::numeric_limits<double>::max() * 0.5 ||
             maximum > std::numeric_limits<double>::max() * 0.5)) {
            throw std::invalid_argument("Parameter '" + name +
                                       "' slider bounds exceed the supported double range.");
        }
        if (type == Type::Integer &&
            (minimum != std::floor(minimum) || maximum != std::floor(maximum) ||
             minimum < std::numeric_limits<int>::min() || maximum > std::numeric_limits<int>::max())) {
            throw std::invalid_argument("Parameter '" + name + "' needs 32-bit integer bounds.");
        }
        if (scale == Scale::Log && (type != Type::Float || minimum <= 0.0)) {
            throw std::invalid_argument("Parameter '" + name + "' needs positive float bounds for log scale.");
        }
    }
    ValidateValue(defaultValue);
}

ScriptedBrushTool::Inputs ScriptedBrushTool::DefineInputs(
    ScriptEngine& engine, std::shared_ptr<EvaluationContext> context) {
    engine.DefineFunction("deterrace", 0, 0, [context](std::span<const double>) {
        if (!context || !context->grid || !context->elevations ||
            !context->deterracedElevations) {
            throw ScriptError("deterrace() is only available during brush evaluation.");
        }
        if (context->index >= context->deterracedElevations->size()) {
            throw ScriptError("deterrace() encountered an invalid vertex index.");
        }
        return static_cast<double>((*context->deterracedElevations)[context->index]);
    });
    engine.DefineFunction("gaussian", 3, 3, [context](std::span<const double> a) {
        if (!context || !context->grid || !context->elevations) {
            throw ScriptError("gaussian() is only available during brush evaluation.");
        }
        if (a[2] != 0.0 && a[2] != 1.0) {
            throw ScriptError("gaussian() distance unit must be 0 (kilometres) or 1 (miles).");
        }
        if (!std::isfinite(a[1]) || a[1] <= 0.0 || a[1] > std::numeric_limits<float>::max()) {
            throw ScriptError("gaussian() sigma must be a positive finite float.");
        }
        const auto value = TrySampleGaussian(*context->grid, *context->elevations, context->index,
            {a[2] == 0.0 ? BrushDistanceUnit::Kilometres : BrushDistanceUnit::Miles,
             a[0], static_cast<float>(a[1])}, context->validity);
        if (!value) throw EmptyGaussianNeighbourhood();
        return *value;
    });
    return {&engine.DefineVariable("x"), &engine.DefineVariable("y"),
            &engine.DefineVariable("z"), &engine.DefineVariable("lat"),
            &engine.DefineVariable("lon"), &engine.DefineVariable("elevation"),
            &engine.DefineVariable("weight"), &engine.DefineVariable("distance"),
            &engine.DefineVariable("radius"), &engine.DefineVariable("lower"),
            &engine.DefineVariable("upper"), &engine.DefineVariable("elapsed"),
            &engine.DefineVariable("rate")};
}

void ScriptedBrushTool::ValidateParameters(const std::vector<ScriptParameter>& parameters) {
    ScriptEngine engine;
    DefineInputs(engine);
    for (const auto& parameter : parameters) {
        parameter.Validate();
        if (!parameter.units.empty()) {
            const auto unit = std::find_if(parameters.begin(), parameters.end(),
                [&](const auto& candidate) { return candidate.name == parameter.units; });
            if (parameter.type != ScriptParameter::Type::Float || unit == parameters.end() ||
                unit->type != ScriptParameter::Type::Choice ||
                unit->choices != std::vector<std::string>{"Kilometres", "Miles"}) {
                throw std::invalid_argument("Parameter '" + parameter.name +
                    "' units must reference a Kilometres/Miles choice parameter.");
            }
        }
        if (parameter.type == ScriptParameter::Type::Choice) {
            engine.DefineStringVariable(parameter.name);
        } else {
            engine.DefineVariable(parameter.name);
        }
    }
}

ScriptedBrushTool::ScriptedBrushTool(std::string name) : name_(std::move(name)) {
    SetScript(DefaultScript, {});
}

std::unique_ptr<BrushTool> ScriptedBrushTool::Clone() const {
    std::lock_guard lock(mutex_);
    return std::make_unique<CapturedScriptedBrush>(
        name_, settings_, script_->GetSource(), parameters_, parameterValues_);
}

std::string ScriptedBrushTool::GetScript() const {
    std::lock_guard lock(mutex_);
    return script_->GetSource();
}

void ScriptedBrushTool::SetScript(std::string_view source) {
    std::lock_guard lock(mutex_);
    auto compiled = engine_.Compile(source);
    script_.emplace(std::move(compiled));
}

void ScriptedBrushTool::SetScript(std::string_view source,
                                  const std::vector<ScriptParameter>& parameters,
                                  const std::vector<ScriptParameterValue>& values) {
    std::lock_guard lock(mutex_);
    if (!values.empty() && values.size() != parameters.size()) {
        throw std::invalid_argument("Script parameter value count does not match definitions.");
    }
    ValidateParameters(parameters);
    ScriptEngine engine;
    auto context = std::make_shared<EvaluationContext>();
    auto inputs = DefineInputs(engine, context);
    auto definitions = parameters;
    std::vector<ScriptParameterValue> currentValues;
    std::vector<std::variant<double*, std::string*>> bindings;
    for (std::size_t i = 0; i < parameters.size(); ++i) {
        const auto& parameter = parameters[i];
        parameter.Validate();
        const auto& value = values.empty() ? parameter.defaultValue : values[i];
        parameter.ValidateValue(value);
        currentValues.push_back(value);
        if (parameter.type == ScriptParameter::Type::Choice) {
            bindings.emplace_back(&engine.DefineStringVariable(parameter.name, std::get<std::string>(value)));
        } else {
            bindings.emplace_back(&engine.DefineVariable(parameter.name, std::get<double>(value)));
        }
    }
    auto compiled = engine.Compile(source);
    engine_ = std::move(engine);
    inputs_ = inputs;
    context_ = std::move(context);
    script_.emplace(std::move(compiled));
    parameters_ = std::move(definitions);
    parameterValues_ = std::move(currentValues);
    parameterBindings_ = std::move(bindings);
}

std::vector<ScriptParameter> ScriptedBrushTool::GetParameters() const {
    std::lock_guard lock(mutex_);
    return parameters_;
}

std::vector<ScriptParameterValue> ScriptedBrushTool::GetParameterValues() const {
    std::lock_guard lock(mutex_);
    return parameterValues_;
}

void ScriptedBrushTool::SetParameterValue(std::size_t index, const ScriptParameterValue& value) {
    std::lock_guard lock(mutex_);
    parameters_.at(index).ValidateValue(value);
    parameterValues_.at(index) = value;
}

std::vector<std::size_t> ScriptedBrushTool::Apply(
    const SphericalGridSnapshot& grid, glm::dvec3 center, std::vector<float>& elevations,
    const BrushSettings& settings, double elapsedSeconds) const {
    std::lock_guard lock(mutex_);
    const auto& parameters = settings_;
    const double lower = std::min(parameters.rangeBetween, parameters.rangeAnd);
    const double upper = std::max(parameters.rangeBetween, parameters.rangeAnd);
    if (parameters.output != ScriptedBrushSettings::Output::Normalized &&
        parameters.output != ScriptedBrushSettings::Output::Elevation) {
        throw std::invalid_argument("Scripted brush output mode is invalid.");
    }
    engine_.SetNoiseSeed(parameters.seed);
    if (!std::isfinite(settings.raiseLowerRate) || settings.raiseLowerRate <= 0.0) {
        throw std::invalid_argument("Brush rate must be finite and positive.");
    }
    context_->grid = &grid;
    context_->elevations = &elevations;
    context_->validity = settings.validity;
    static thread_local std::vector<float> deterracedElevations;
    if (script_->GetSource().find("deterrace") != std::string::npos) {
        DeterraceFilter deterrace;
        deterracedElevations = deterrace.Apply(grid, elevations, settings.validity);
        context_->deterracedElevations = &deterracedElevations;
    } else {
        context_->deterracedElevations = nullptr;
    }
    struct ResetContext {
        EvaluationContext& context;
        ~ResetContext() { context = {}; }
    } reset{*context_};
    const auto common = parameters.application == BrushApplication::Noise ?
        static_cast<const NoiseSettings&>(parameters) : NoiseSettings{};
    return ApplyNoiseSampler(grid, center, elevations, settings, elapsedSeconds, common,
        [&](const NoiseSample& sample) -> std::optional<double> {
            context_->index = sample.index;
            *inputs_.x = sample.position.x;
            *inputs_.y = sample.position.y;
            *inputs_.z = sample.position.z;
            *inputs_.latitude = glm::degrees(std::atan2(
                sample.location.z, std::hypot(sample.location.x, sample.location.y)));
            *inputs_.longitude = glm::degrees(std::atan2(sample.location.y, sample.location.x));
            *inputs_.elevation = sample.elevation;
            *inputs_.weight = sample.weight;
            *inputs_.distance = sample.distance;
            *inputs_.radius = settings.radius;
            *inputs_.lower = lower;
            *inputs_.upper = upper;
            *inputs_.elapsed = elapsedSeconds;
            *inputs_.rate = settings.raiseLowerRate;
            // Discard script assignments to parameters between vertices, just like inputs.
            for (std::size_t i = 0; i < parameterBindings_.size(); ++i) {
                if (auto* number = std::get_if<double*>(&parameterBindings_[i])) {
                    **number = std::get<double>(parameterValues_[i]);
                } else {
                    *std::get<std::string*>(parameterBindings_[i]) =
                        std::get<std::string>(parameterValues_[i]);
                }
            }
            double value;
            try {
                value = script_->Evaluate();
            } catch (const EmptyGaussianNeighbourhood&) {
                if (settings.writeNoData && !settings.validity.empty() &&
                    !settings.validity[sample.index]) return std::nullopt;
                throw;
            }
            if (!std::isfinite(value)) {
                throw ScriptError("The brush script returned a non-finite value.");
            }
            if (parameters.application != BrushApplication::Noise ||
                parameters.output == ScriptedBrushSettings::Output::Normalized ||
                upper == lower) {
                return value;
            }
            return (std::clamp(value, lower, upper) - lower) / (upper - lower) * 2.0 - 1.0;
        }, parameters.application);
}
