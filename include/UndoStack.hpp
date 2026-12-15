#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

class UndoableCommand {
public:
    virtual ~UndoableCommand() = default;
    virtual void redo() = 0;
    virtual void undo() = 0;
};

class UndoStack {
public:
    void Execute(std::unique_ptr<UndoableCommand> command) {
        execute(std::move(command), 0);
    }

    // The caller must include all memory retained by the command in this value.
    // Existing redo entries are counted until the new command succeeds.
    void ExecuteAutomation(std::unique_ptr<UndoableCommand> command,
                           std::size_t retainedBytes, std::size_t limitBytes) {
        CheckAutomationBudget(retainedBytes, limitBytes);
        execute(std::move(command), retainedBytes);
    }

    // Preflight must be repeated at insertion, since history can change in between.
    void CheckAutomationBudget(std::size_t retainedBytes, std::size_t limitBytes) const {
        if (retainedBytes == 0) {
            throw std::invalid_argument("Automation history accounting must be nonzero.");
        }
        if (automationBytes_ > limitBytes || retainedBytes > limitBytes - automationBytes_) {
            throw std::length_error("Automation history budget exceeded.");
        }
    }

    std::size_t AutomationRetainedBytes() const { return automationBytes_; }
    static std::size_t EntryBytes() { return sizeof(Entry); }
    std::size_t InsertionAllocationBytes() const {
        if (commands_.size() < commands_.capacity()) return 0;
        if (commands_.size() >= std::numeric_limits<std::size_t>::max() / sizeof(Entry)) {
            throw std::length_error("History insertion size overflow.");
        }
        return (commands_.size() + 1) * sizeof(Entry);
    }

private:
    struct Entry {
        std::unique_ptr<UndoableCommand> command;
        std::size_t automationBytes;
    };

    void execute(std::unique_ptr<UndoableCommand> command, std::size_t retainedBytes) {
        if (!command) {
            throw std::invalid_argument("Cannot execute an empty command.");
        }

        commands_.reserve(commands_.size() + 1);
        command->redo();
        for (auto it = commands_.begin() + static_cast<std::ptrdiff_t>(cursor_);
             it != commands_.end(); ++it) {
            automationBytes_ -= it->automationBytes;
        }
        commands_.erase(commands_.begin() + static_cast<std::ptrdiff_t>(cursor_),
                        commands_.end());
        commands_.push_back({std::move(command), retainedBytes});
        automationBytes_ += retainedBytes;
        ++cursor_;
        ++revision_;
    }

public:
    bool Undo() {
        if (!CanUndo()) {
            return false;
        }
        commands_[cursor_ - 1].command->undo();
        --cursor_;
        ++revision_;
        return true;
    }

    bool Redo() {
        if (!CanRedo()) {
            return false;
        }
        commands_[cursor_].command->redo();
        ++cursor_;
        ++revision_;
        return true;
    }

    bool CanUndo() const { return cursor_ > 0; }
    bool CanRedo() const { return cursor_ < commands_.size(); }
    std::size_t Size() const { return commands_.size(); }
    std::size_t UndoCount() const { return cursor_; }
    std::uint64_t Revision() const { return revision_; }

    void Clear() {
        commands_.clear();
        automationBytes_ = 0;
        cursor_ = 0;
        // Callers also clear history when replacing the document or grid.
        ++revision_;
    }

private:
    std::vector<Entry> commands_;
    std::size_t cursor_ = 0;
    std::size_t automationBytes_ = 0;
    std::uint64_t revision_ = 0;
};