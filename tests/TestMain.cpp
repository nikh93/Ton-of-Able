#include <juce_core/juce_core.h>
#include <iostream>

namespace
{
// Test names and messages on stdout, so a failure (or a library's own error
// output) can be attributed to its test in the ctest log.
struct ConsoleLogger final : juce::Logger
{
    void logMessage (const juce::String& message) override { std::cout << message << std::endl; }
};
} // namespace

int main()
{
    ConsoleLogger consoleLogger;
    juce::Logger::setCurrentLogger (&consoleLogger);
    struct ResetLogger { ~ResetLogger() { juce::Logger::setCurrentLogger (nullptr); } } resetLogger;
    juce::UnitTestRunner runner;
    runner.setAssertOnFailure (false);
    runner.runAllTests();

    int failures = 0;
    for (int index = 0; index < runner.getNumResults(); ++index)
        if (const auto* result = runner.getResult (index); result != nullptr && result->failures != 0)
        {
            failures += result->failures;
            std::cerr << result->unitTestName << ": " << result->subcategoryName << " failed\n";
        }
    std::cout << runner.getNumResults() << " test sections, " << failures << " failures\n";

    return failures == 0 ? 0 : 1;
}
