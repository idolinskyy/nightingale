find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent Svg)

qt_add_executable(gui_app src/main.cpp)

qt_add_resources(gui_app "icons"
    PREFIX "/"
    FILES "resources/icons.qrc")

qt_add_resources(gui_app "samples"
    PREFIX "/"
    BASE "${PROJECT_SOURCE_DIR}"
    FILES "${PROJECT_SOURCE_DIR}/examples/можливості.слв")

set_target_properties(gui_app PROPERTIES
    AUTOMOC ON
    AUTOUIC ON
    AUTORCC OFF
    WIN32_EXECUTABLE ON
    MACOSX_BUNDLE ON
)

target_link_libraries(gui_app PRIVATE
    nightingale::Core
    Qt6::Widgets
    Qt6::Concurrent
    Qt6::Svg
    Project::Options
    Project::Warnings
    Project::StrictWarnings
)
set_target_properties(gui_app PROPERTIES OUTPUT_NAME "nightingale-gui")
