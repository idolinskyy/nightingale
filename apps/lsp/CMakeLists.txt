add_executable(lsp_app src/main.cpp)

target_link_libraries(lsp_app PRIVATE
    nightingale::Core
    Project::Options
    Project::Warnings
    Project::StrictWarnings)

set_target_properties(lsp_app PROPERTIES OUTPUT_NAME "nightingale-lsp")
