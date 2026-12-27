add_library(core_lib
    src/frontend/lexer.cpp
    src/frontend/format.cpp
    src/frontend/names.cpp
    src/frontend/parser.cpp
    src/bytecode/compiler.cpp
    src/bytecode/disassemble.cpp
    src/bytecode/image.cpp
    src/bytecode/verify.cpp
    src/vm/vm.cpp
    src/engine.cpp)

add_library(nightingale::Core ALIAS core_lib)

target_include_directories(core_lib
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(core_lib PUBLIC cxx_std_23)

find_package(ZLIB REQUIRED)

target_link_libraries(core_lib PRIVATE
    Project::Options
    Project::Warnings
    Project::StrictWarnings
    ZLIB::ZLIB
)

option(ENABLE_HUNSPELL "Use Hunspell for Ukrainian name forms when available" ON)
if(ENABLE_HUNSPELL)
    find_path(HUNSPELL_INCLUDE_DIR NAMES hunspell/hunspell.hxx)
    find_library(HUNSPELL_LIBRARY NAMES hunspell-1.7 hunspell)
    find_file(HUNSPELL_UK_AFF NAMES uk_UA.aff
        PATHS /usr/share/hunspell /usr/local/share/hunspell /usr/share/myspell/dicts)
    if(HUNSPELL_UK_AFF)
        get_filename_component(HUNSPELL_UK_DIR "${HUNSPELL_UK_AFF}" DIRECTORY)
        find_file(HUNSPELL_UK_DIC NAMES uk_UA.dic PATHS "${HUNSPELL_UK_DIR}" NO_DEFAULT_PATH)
    endif()
    if(HUNSPELL_INCLUDE_DIR AND HUNSPELL_LIBRARY)
        target_include_directories(core_lib PRIVATE "${HUNSPELL_INCLUDE_DIR}")
        target_link_libraries(core_lib PRIVATE "${HUNSPELL_LIBRARY}")
        target_compile_definitions(core_lib PRIVATE NGL_USE_HUNSPELL=1)
        if(HUNSPELL_UK_AFF AND HUNSPELL_UK_DIC)
            target_compile_definitions(core_lib PRIVATE
                NGL_HUNSPELL_AFF="${HUNSPELL_UK_AFF}"
                NGL_HUNSPELL_DIC="${HUNSPELL_UK_DIC}")
            message(STATUS "Ukrainian name forms: Hunspell, configure-time fallback ${HUNSPELL_UK_DIR}")
        else()
            message(STATUS "Ukrainian name forms: Hunspell, dictionary searched at run time")
        endif()
    else()
        message(STATUS "Ukrainian name forms: suffix fallback (Hunspell library not found)")
    endif()
else()
    message(STATUS "Ukrainian name forms: suffix fallback (Hunspell disabled)")
endif()

option(ENABLE_GMP "Use GMP for exact integers beyond ordinary number range" ON)
if(ENABLE_GMP)
    find_path(GMP_INCLUDE_DIR NAMES gmp.h)
    find_library(GMP_LIBRARY NAMES gmp)
    if(GMP_INCLUDE_DIR AND GMP_LIBRARY)
        target_include_directories(core_lib PUBLIC "${GMP_INCLUDE_DIR}")
        target_link_libraries(core_lib PUBLIC "${GMP_LIBRARY}")
        target_compile_definitions(core_lib PUBLIC NGL_USE_GMP=1)
        message(STATUS "Exact integers: GMP")
    else()
        message(STATUS "Exact integers: ordinary numbers (GMP not found)")
    endif()
else()
    message(STATUS "Exact integers: ordinary numbers (GMP disabled)")
endif()
