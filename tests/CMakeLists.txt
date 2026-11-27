find_package(Catch2 3 CONFIG QUIET)
if(NOT Catch2_FOUND)
    include(FetchContent)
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
endif()

add_executable(unit_tests
    test_lexer.cpp
    test_parser.cpp
    test_vm.cpp
    test_lsp.cpp
    test_cli.cpp)

if(TARGET lsp_app)
    target_compile_definitions(unit_tests PRIVATE NIGHTINGALE_LSP_PATH="$<TARGET_FILE:lsp_app>")
    add_dependencies(unit_tests lsp_app)
endif()

if(TARGET cli_app)
    target_compile_definitions(unit_tests PRIVATE NIGHTINGALE_CLI_PATH="$<TARGET_FILE:cli_app>")
    add_dependencies(unit_tests cli_app)
endif()

target_compile_definitions(unit_tests PRIVATE
    NIGHTINGALE_EXAMPLE_PATH="${PROJECT_SOURCE_DIR}/examples/чек.слв"
    NIGHTINGALE_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples")

target_include_directories(unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/libs/core/src")

find_package(ZLIB REQUIRED)
target_link_libraries(unit_tests PRIVATE
    nightingale::Core
    Project::Options
    Catch2::Catch2WithMain
    Project::Warnings
    ZLIB::ZLIB)

if(BUILD_GUI)
    find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent Svg)
    target_sources(unit_tests PRIVATE test_gui.cpp)
    target_link_libraries(unit_tests PRIVATE gui_icons Qt6::Widgets Qt6::Concurrent Qt6::Svg)
endif()

include(Catch)
catch_discover_tests(unit_tests)

if(BUILD_GUI AND UNIX AND NOT APPLE)
    add_test(NAME linux-qt-bundle
             COMMAND /bin/sh "${CMAKE_SOURCE_DIR}/packaging/linux/bundle-test.sh" "${CMAKE_BINARY_DIR}")
endif()
