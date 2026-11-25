find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent Svg)

add_library(gui_icons OBJECT resources/icons.qrc)
set_target_properties(gui_icons PROPERTIES
    AUTORCC ON
    AUTOMOC OFF
    AUTOUIC OFF)
target_link_libraries(gui_icons PUBLIC Qt6::Core)

qt_add_executable(gui_app src/main.cpp)

file(GLOB nightingale_examples CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/examples/*.слв")
qt_add_resources(gui_app "samples"
    PREFIX "/"
    BASE "${PROJECT_SOURCE_DIR}"
    FILES ${nightingale_examples})

set_target_properties(gui_app PROPERTIES
    AUTOMOC ON
    AUTOUIC ON
    AUTORCC OFF
    WIN32_EXECUTABLE ON
    MACOSX_BUNDLE ON
)

target_link_libraries(gui_app PRIVATE
    gui_icons
    nightingale::Core
    Qt6::Widgets
    Qt6::Concurrent
    Qt6::Svg
    Project::Options
    Project::Warnings
    Project::StrictWarnings
)
set_target_properties(gui_app PROPERTIES OUTPUT_NAME "nightingale-gui")
