#pragma once

#include <source_location>
#include <string_view>

// Clang before 15 has no std::source_location with GCC's library (used by
// clang-tidy): the builtins it is made of instead.
#ifdef __cpp_lib_source_location
#define MEDIT_PROFILE_FILE std::source_location::current().file_name()
#define MEDIT_PROFILE_FUNCTION std::source_location::current().function_name()
#define MEDIT_PROFILE_LINE std::source_location::current().line()
#else
#define MEDIT_PROFILE_FILE __builtin_FILE()
#define MEDIT_PROFILE_FUNCTION __builtin_FUNCTION()
#define MEDIT_PROFILE_LINE __builtin_LINE()
#endif

/// Used in scope that you want to profile
struct ProfileDuration {
    /// Note that the profile scope function uses the pointer to
    /// the underlying data, and the user must therefore use constants that
    /// survives the whole execution the program, like with string literals
    /// The motivation for this is to save data and performance when used a lot
    ProfileDuration(std::string_view name = MEDIT_PROFILE_FILE,
                    std::string_view data2 = MEDIT_PROFILE_FUNCTION,
                    int = MEDIT_PROFILE_LINE);

    ProfileDuration(const ProfileDuration &) = delete;
    ProfileDuration(ProfileDuration &&) = delete;
    ProfileDuration &operator=(const ProfileDuration &) = delete;
    ProfileDuration &operator=(ProfileDuration &&) = delete;

    ~ProfileDuration();

    std::string_view name;
    std::string_view data2;
    int line;
};

/// Here the value is stored, so you can use temporary data
void profileInstant(std::string_view value);

/// Just called once from main
void enableProfiling();

void disableProfiling();

void setProfilerThreadName(std::string name);

#define PROFILE_FUNCTION()                                                     \
    auto profileDurationScopeVariable = ProfileDuration {}
