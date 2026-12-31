#pragma once
#include <format>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

// A minimal test framework. Usage:
//   TEST(Colors_can_be_mixed) { CHECK(1 + 1 == 2); CHECK_EQUAL(Sum(1, 1), 2); }

struct TestCase {
    const char* name;
    void (*run)();
};

std::vector<TestCase>& AllTests();

struct TestRegistration {
    TestRegistration(const char* name, void (*run)()) { AllTests().push_back({name, run}); }
};

// Ends the test at the first failure.
struct TestFailure {
    std::string message;
};

[[noreturn]] void Fail(const char* file, int line, std::string_view message);

template <class T>
inline constexpr bool kPrintable = std::is_default_constructible_v<std::formatter<std::decay_t<T>, char>>;

template <class A, class B>
void CheckEqual(const A& actual, const B& expected, const char* text, const char* file, int line)
{
    if (actual == expected) return;
    if constexpr (kPrintable<A> && kPrintable<B>) {
        Fail(file, line, std::format("{} is {}, expected {}", text, actual, expected));
    } else {
        Fail(file, line, std::format("{} has an unexpected value", text));
    }
}

#define TEST(name)                                                                                                    \
    static void name();                                                                                               \
    static const TestRegistration name##_registration(#name, name);                                                   \
    static void name()

#define CHECK(...) ((__VA_ARGS__) ? void() : Fail(__FILE__, __LINE__, "Not true: " #__VA_ARGS__))
#define CHECK_EQUAL(actual, expected) CheckEqual((actual), (expected), #actual, __FILE__, __LINE__)
