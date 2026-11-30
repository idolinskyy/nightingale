include(FetchContent)
FetchContent_Declare(
    replxx
    GIT_REPOSITORY https://github.com/AmokHuginnsson/replxx.git
    GIT_TAG release-0.0.4
    GIT_SHALLOW TRUE
    SYSTEM)
set(replxx_shared ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS OFF)
FetchContent_MakeAvailable(replxx)
set(BUILD_SHARED_LIBS ${replxx_shared})
if(TARGET replxx)
    set_target_properties(replxx PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_CLANG_TIDY ""
        COMPILE_WARNING_AS_ERROR OFF)
    target_compile_options(replxx PRIVATE
        $<$<OR:$<CXX_COMPILER_ID:Clang>,$<CXX_COMPILER_ID:AppleClang>,$<CXX_COMPILER_ID:GNU>>:-w>)
endif()

add_executable(cli_app src/main.cpp src/console.cpp)

target_link_libraries(cli_app PRIVATE nightingale::Core Project::Options Project::Warnings Project::StrictWarnings replxx)

set_target_properties(cli_app PROPERTIES OUTPUT_NAME "nightingale")
