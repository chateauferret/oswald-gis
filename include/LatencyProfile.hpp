#pragma once

#include <chrono>
#include <cstddef>

enum class LatencyStage : std::size_t {
    BrushApply,
    BrushUpload,
    SelectionApply,
    SelectionVertices,
    SelectionUpload,
    HoverPick,
    BrushPick,
    SelectionPick,
    HoverNearest,
    RingOuter,
    RingInner,
    HoverFormat,
    SelectionValidate,
    SelectionBufferUpload,
    WireWeightBuild,
    WireWeightUpload,
    SyncPrior,
    HoverComposite,
    TerrainBufferQueries,
    Count
};

enum class LatencyGpuStage : std::size_t {
    Composite, Globe, Wireframe, Count
};

enum class LatencyCounter : std::size_t { BrushChanged, SelectionChanged, Count };

class LatencyProfileSink {
public:
    virtual ~LatencyProfileSink() = default;
    virtual void Add(LatencyStage stage, double milliseconds) = 0;
    virtual void BeginGpu(LatencyGpuStage stage) = 0;
    virtual void EndGpu(LatencyGpuStage stage) = 0;
    // Profiling-only: a sink may drain the GPU here to separate waiting from work.
    virtual void Synchronize(LatencyStage) {}
    virtual void AddCount(LatencyCounter, std::size_t) {}
};

inline thread_local LatencyProfileSink* latencyProfileSink = nullptr;

inline void latencyProfileSynchronize(LatencyStage stage) {
    if (latencyProfileSink) latencyProfileSink->Synchronize(stage);
}

inline void latencyProfileCount(LatencyCounter counter, std::size_t value) {
    if (latencyProfileSink) latencyProfileSink->AddCount(counter, value);
}

class LatencyProfileScope {
public:
    explicit LatencyProfileScope(LatencyStage stage) : stage_(stage), sink_(latencyProfileSink) {
        if (sink_) start_ = std::chrono::steady_clock::now();
    }
    ~LatencyProfileScope() {
        if (sink_) {
            const auto elapsed = std::chrono::steady_clock::now() - start_;
            sink_->Add(stage_, std::chrono::duration<double, std::milli>(elapsed).count());
        }
    }

private:
    LatencyStage stage_;
    LatencyProfileSink* sink_;
    std::chrono::steady_clock::time_point start_;
};

class LatencyGpuProfileScope {
public:
    explicit LatencyGpuProfileScope(LatencyGpuStage stage)
        : stage_(stage), sink_(latencyProfileSink) {
        if (sink_) sink_->BeginGpu(stage_);
    }
    ~LatencyGpuProfileScope() {
        if (sink_) sink_->EndGpu(stage_);
    }

private:
    LatencyGpuStage stage_;
    LatencyProfileSink* sink_;
};
