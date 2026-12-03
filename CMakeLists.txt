cmake_minimum_required(VERSION 4.3.3)
project(exchange)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# C++26 static reflection (P2996: ^^, [: :], template for, <meta>). GCC gates
# it behind -freflection on top of -std=c++26, and GCC 16 is the first release
# that has it; the presets pin the compiler to g++-16. Probed rather than
# version-checked so an unsuitable compiler fails here, not mid-build.
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_FLAGS -freflection)
check_cxx_source_compiles([=[
#include <meta>
static_assert(__cpp_impl_reflection >= 202506L);
struct Probe { int field; };
static_assert(std::meta::identifier_of(^^Probe::field) == "field");
int main() {}
]=] EXCHANGE_HAS_REFLECTION)
unset(CMAKE_REQUIRED_FLAGS)
if(NOT EXCHANGE_HAS_REFLECTION)
    message(FATAL_ERROR
        "${CMAKE_CXX_COMPILER} (${CMAKE_CXX_COMPILER_ID} "
        "${CMAKE_CXX_COMPILER_VERSION}) lacks C++26 reflection (-freflection); "
        "use g++-16 or newer via a preset. If you switched compilers, "
        "reconfigure with `cmake --preset <name> --fresh`.")
endif()
# Directory-scoped and ahead of every target, so it reaches all of ours —
# including flash1_adapter, which deliberately does not link debug_options.
# Keyed on each target's CXX_STANDARD because GCC rejects -freflection below
# C++26, and FetchContent'd deps (googlebenchmark builds as C++17) inherit
# directory options too.
add_compile_options(
    "$<$<VERSION_GREATER_EQUAL:$<TARGET_PROPERTY:CXX_STANDARD>,26>:-freflection>")

# Which sanitizer set the Debug config carries. ASan and TSan are mutually
# exclusive, hence a selectable knob rather than a hardcoded list.
# One tree per value; see the `debug` and `tsan` configure presets.
set(EXCHANGE_SANITIZER "address" CACHE STRING
    "Sanitizer set for the Debug config: address | thread | none")
set_property(CACHE EXCHANGE_SANITIZER PROPERTY STRINGS address thread none)

if(EXCHANGE_SANITIZER STREQUAL "address")
    set(SANITIZERS -fsanitize=address -fsanitize=undefined -fsanitize=leak)
elseif(EXCHANGE_SANITIZER STREQUAL "thread")
    # No UBSan here: -fsanitize=undefined and =thread coexist, but the pair
    # inflates an already slow build for no extra coverage of the rings.
    set(SANITIZERS -fsanitize=thread)
elseif(EXCHANGE_SANITIZER STREQUAL "none")
    set(SANITIZERS)
else()
    message(FATAL_ERROR
        "EXCHANGE_SANITIZER must be one of: address, thread, none "
        "(got '${EXCHANGE_SANITIZER}')")
endif()

# Create a virtual target for common compiler options
add_library(debug_options INTERFACE)
target_compile_options(debug_options INTERFACE
    $<$<CONFIG:Debug>:
        -Og -g3 -ggdb -Wall -Wextra
        -Wpedantic -Wshadow
        -Wconversion
        ${SANITIZERS}
        # _GLIBCXX_ASSERTIONS, not _GLIBCXX_DEBUG: libstdc++'s debug-mode
        # iterators are not consteval-safe, so <meta> (std::define_static_array,
        # std::meta::members_of, ...) fails to compile under _GLIBCXX_DEBUG with
        # GCC 16. It cannot be scoped to non-reflecting TUs either — it changes
        # container layouts, so mixing it is an ODR violation. Assertions keep
        # the bounds/precondition checks; what is lost is iterator-invalidation
        # tracking. Revisit once libstdc++ fixes debug mode under reflection.
        -D_GLIBCXX_ASSERTIONS
    >
)
target_link_options(debug_options INTERFACE
    $<$<CONFIG:Debug>:
        ${SANITIZERS}
    >
)

# Engine
add_library(engine
    src/engine/OrderBook.cpp
    src/engine/MatchingEngine.cpp
    src/engine/Order.cpp
)

target_include_directories(engine
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(engine PUBLIC debug_options)

# Create the executable
add_executable(app src/main.cpp)

# Link the executable with your engine library and the compiler options
target_link_libraries(app PRIVATE engine debug_options)

# Net code
add_subdirectory(src/net)

# Tests (networking layer only — the engine has none by design; see
# CLAUDE.md). enable_testing() must be at the top level for ctest to see them.
enable_testing()
add_subdirectory(tests)

# Benchmarking
add_subdirectory(bench)
