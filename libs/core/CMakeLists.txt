add_library(core_lib
    src/frontend/lexer.cpp
    src/frontend/parser.cpp
    src/bytecode/compiler.cpp
    src/bytecode/disassemble.cpp
    src/vm/vm.cpp
    src/engine.cpp)

add_library(nightingale::Core ALIAS core_lib)

target_include_directories(core_lib
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(core_lib PUBLIC cxx_std_23)

target_link_libraries(core_lib PRIVATE
    Project::Options
    Project::Warnings
    Project::StrictWarnings
)
