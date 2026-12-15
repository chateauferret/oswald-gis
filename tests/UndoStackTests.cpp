#include "UndoStack.hpp"

#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

class ValueCommand final : public UndoableCommand {
public:
    ValueCommand(int& value, int next) : value_(value), previous_(value), next_(next) {}

    void redo() override { value_ = next_; }
    void undo() override { value_ = previous_; }

private:
    int& value_;
    int previous_;
    int next_;
};

class FailingCommand final : public UndoableCommand {
public:
    void redo() override { throw std::runtime_error("expected command failure"); }
    void undo() override {}
};

void testHistory() {
    int value = 0;
    UndoStack stack;
    const auto revision = stack.Revision();
    check(!stack.Undo() && !stack.Redo(), "Empty history changed state.");
    check(stack.Revision() == revision, "Empty undo/redo advanced the revision.");
    stack.Execute(std::make_unique<ValueCommand>(value, 1));
    stack.Execute(std::make_unique<ValueCommand>(value, 2));
    check(stack.Revision() == revision + 2 && stack.UndoCount() == 2,
          "Executing commands did not update the history revision and position.");
    check(value == 2 && stack.Size() == 2 && stack.CanUndo() && !stack.CanRedo(),
          "Commands were not applied and recorded.");
    check(stack.Undo() && value == 1, "Undo did not restore the previous state.");
    check(stack.Undo() && value == 0 && !stack.CanUndo(), "Undo did not reach the initial state.");
    check(stack.Redo() && value == 1, "Redo did not reapply the first command.");
    check(stack.Redo() && value == 2 && !stack.CanRedo(), "Redo did not reach the latest state.");

    check(stack.Undo(), "Could not prepare to replace the redo branch.");
    stack.Execute(std::make_unique<ValueCommand>(value, 3));
    check(value == 3 && stack.Size() == 2 && !stack.CanRedo(),
          "A new command did not discard the obsolete redo branch.");
    stack.Clear();
    check(stack.Size() == 0 && !stack.CanUndo() && !stack.CanRedo(),
          "Clearing history retained commands.");
}

void testFailedCommandsPreserveHistory() {
    int value = 0;
    UndoStack stack;
    stack.Execute(std::make_unique<ValueCommand>(value, 1));
    stack.Undo();
    const auto revision = stack.Revision();
    try {
        stack.Execute(std::make_unique<FailingCommand>());
        throw std::runtime_error("Expected a failing command to throw.");
    } catch (const std::runtime_error& error) {
        check(std::string_view(error.what()) == "expected command failure",
              "Unexpected command failure.");
    }
    check(value == 0 && stack.Size() == 1 && stack.CanRedo(),
          "Failed execution changed state or destroyed redo history.");
    check(stack.Revision() == revision, "Failed execution advanced the history revision.");
    check(stack.Redo() && value == 1, "Redo history was unusable after failed execution.");
}

void testAutomationAccounting() {
    int value = 0;
    UndoStack stack;
    stack.ExecuteAutomation(std::make_unique<ValueCommand>(value, 1), 60, 100);
    stack.CheckAutomationBudget(40, 100);
    bool preflightRejected = false;
    try { stack.CheckAutomationBudget(41, 100); }
    catch (const std::length_error&) { preflightRejected = true; }
    check(preflightRejected && value == 1 && stack.AutomationRetainedBytes() == 60,
          "History budget preflight modified state or admitted an over-budget command.");
    stack.ExecuteAutomation(std::make_unique<ValueCommand>(value, 2), 40, 100);
    check(stack.AutomationRetainedBytes() == 100 && value == 2,
          "Automation history did not count the exact budget.");
    stack.Undo();
    check(stack.AutomationRetainedBytes() == 100, "Undo freed retained redo history.");
    bool rejected = false;
    try { stack.ExecuteAutomation(std::make_unique<ValueCommand>(value, 3), 1, 100); }
    catch (const std::length_error&) { rejected = true; }
    check(rejected && value == 1 && stack.CanRedo() && stack.AutomationRetainedBytes() == 100,
          "Budget rejection changed state or discarded the redo branch.");
    try { stack.ExecuteAutomation(std::make_unique<FailingCommand>(), 1, 101); }
    catch (const std::runtime_error&) {}
    check(stack.CanRedo() && stack.AutomationRetainedBytes() == 100,
          "Failed command changed history accounting.");
    stack.Execute(std::make_unique<ValueCommand>(value, 4));
    check(stack.AutomationRetainedBytes() == 60 && value == 4,
          "Manual branch replacement did not release discarded automation history.");
    stack.ExecuteAutomation(std::make_unique<ValueCommand>(value, 5), 40, 100);
    check(stack.AutomationRetainedBytes() == 100, "Freed history budget was not reusable.");
    stack.Clear();
    check(stack.AutomationRetainedBytes() == 0, "Clearing history retained automation bytes.");
    rejected = false;
    try { stack.ExecuteAutomation(std::make_unique<ValueCommand>(value, 6), 0, 100); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected && stack.Size() == 0, "Unaccounted automation command was accepted.");
    stack.ExecuteAutomation(std::make_unique<ValueCommand>(value, 7),
                            std::numeric_limits<std::size_t>::max() - 1,
                            std::numeric_limits<std::size_t>::max());
    rejected = false;
    try {
        stack.ExecuteAutomation(std::make_unique<ValueCommand>(value, 8), 2,
                                std::numeric_limits<std::size_t>::max());
    } catch (const std::length_error&) { rejected = true; }
    check(rejected && value == 7 &&
          stack.AutomationRetainedBytes() == std::numeric_limits<std::size_t>::max() - 1,
          "Automation history budget arithmetic overflowed.");
}

} // namespace

int main() {
    try {
        testHistory();
        testFailedCommandsPreserveHistory();
        testAutomationAccounting();
        std::cout << "Undo stack tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Undo stack test failed: " << error.what() << '\n';
        return 1;
    }
}