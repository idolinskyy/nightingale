include(FetchContent)

set(NIGHTINGALE_CATCH2_SOURCE "${PROJECT_SOURCE_DIR}/.deps/catch2-src")
if(NOT FETCHCONTENT_SOURCE_DIR_CATCH2 AND EXISTS "${NIGHTINGALE_CATCH2_SOURCE}/CMakeLists.txt")
    set(FETCHCONTENT_SOURCE_DIR_CATCH2 "${NIGHTINGALE_CATCH2_SOURCE}")
endif()

FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.5.2
    GIT_SHALLOW TRUE
    SYSTEM)
FetchContent_MakeAvailable(Catch2)

foreach(catch_target IN ITEMS Catch2 Catch2WithMain)
    if(TARGET ${catch_target})
        target_compile_options(${catch_target} PRIVATE
            $<$<CXX_COMPILER_ID:MSVC>:/w>
            $<$<OR:$<CXX_COMPILER_ID:Clang>,$<CXX_COMPILER_ID:AppleClang>,$<CXX_COMPILER_ID:GNU>>:-w>)
        set_target_properties(${catch_target} PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
    endif()
endforeach()

add_executable(unit_tests
    test_lexer.cpp
    test_parser.cpp
    test_vm.cpp)

target_compile_definitions(unit_tests PRIVATE
    NIGHTINGALE_EXAMPLE_PATH="${PROJECT_SOURCE_DIR}/examples/можливості.слв"
    NIGHTINGALE_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples")

target_include_directories(unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/libs/core/src")

target_link_libraries(unit_tests PRIVATE
    nightingale::Core
    Project::Options
    Catch2::Catch2WithMain
    Project::Warnings)

if(BUILD_GUI)
    find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent Svg)
    target_sources(unit_tests PRIVATE test_gui.cpp)
    target_link_libraries(unit_tests PRIVATE gui_icons Qt6::Widgets Qt6::Concurrent Qt6::Svg)
endif()

include(Catch)
catch_discover_tests(unit_tests)
