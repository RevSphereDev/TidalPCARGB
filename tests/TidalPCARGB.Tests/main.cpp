#include "Demo.h"
#include "Test.h"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>

std::vector<TestCase>& AllTests()
{
    static std::vector<TestCase> tests;
    return tests;
}

void Fail(const char* file, int line, std::string_view message)
{
    throw TestFailure{std::format("{}({}): {}", std::filesystem::path(file).filename().string(), line, message)};
}

// Touches no real hardware. Usage:
//   TidalPCARGB.Tests               all tests
//   TidalPCARGB.Tests Pipe          only tests with "Pipe" in their name
//   TidalPCARGB.Tests --part 2 4    the second of four equal parts, to run them side by side
//   TidalPCARGB.Tests --demo 600    no tests, but something to try the app with, see Demo.h
int main(int argc, char** argv)
{
    if (argc == 3 && std::string_view(argv[1]) == "--demo") return RunDemo(std::atoi(argv[2]));

    std::string_view filter;
    size_t part = 1;
    size_t parts = 1;
    if (argc == 4 && std::string_view(argv[1]) == "--part") {
        part = std::strtoul(argv[2], nullptr, 10);
        parts = std::strtoul(argv[3], nullptr, 10);
        if (part < 1 || part > parts) {
            std::puts("Usage: --part <number> <of how many>");
            return 2;
        }
    } else if (argc > 1) {
        filter = argv[1];
    }

    int passed = 0;
    int failed = 0;
    for (size_t i = part - 1; i < AllTests().size(); i += parts) {
        const TestCase& test = AllTests()[i];
        if (std::string_view(test.name).find(filter) == std::string_view::npos) continue;
        std::string error;
        try {
            test.run();
        } catch (const TestFailure& failure) {
            error = failure.message;
        } catch (const std::exception& exception) {
            error = std::string("Unexpected exception: ") + exception.what();
        }
        error.empty() ? ++passed : ++failed;
        if (!error.empty()) std::printf("FAILED  %s\n        %s\n", test.name, error.c_str());
    }
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed == 0 && passed > 0 ? 0 : 1;
}
