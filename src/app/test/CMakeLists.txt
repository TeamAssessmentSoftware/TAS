# Tests the map engine as one entry.

find_package(unofficial-sqlite3 CONFIG REQUIRED)

add_executable(sa_engine_host_test EngineHostTest.cpp)
target_link_libraries(sa_engine_host_test PRIVATE
    sa::map::cesium
    sa::core::offline
    sa::warnings
    Catch2::Catch2WithMain
    Qt6::Gui
    Qt6::Network
    Qt6::OpenGL
    unofficial::sqlite3::sqlite3
)

add_test(NAME sa_engine_host_test COMMAND sa_engine_host_test)
set_tests_properties(sa_engine_host_test PROPERTIES
    TIMEOUT 900
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
)

find_package(Qt6 REQUIRED COMPONENTS Test GuiPrivate)
add_executable(sa_touch_input_test TouchInputTest.cpp ../EngineView.cpp ../EngineView.h)
set_target_properties(sa_touch_input_test PROPERTIES AUTOMOC ON)
target_include_directories(sa_touch_input_test PRIVATE ..)
target_link_libraries(sa_touch_input_test PRIVATE
    sa::map::cesium
    sa::warnings
    Catch2::Catch2
    Qt6::Widgets
    Qt6::OpenGL
    Qt6::OpenGLWidgets
    Qt6::GuiPrivate
    Qt6::Test
)
add_test(NAME sa_touch_input_test COMMAND sa_touch_input_test)
set_tests_properties(sa_touch_input_test PROPERTIES
    TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;QT_PLUGIN_PATH=set:$<TARGET_FILE_DIR:Qt6::Core>/../plugins;QT_QPA_PLATFORM=set:offscreen"
)

add_executable(sa_qr_code_test QrCodeTest.cpp ../QrCode.cpp ../QrCode.h)
target_include_directories(sa_qr_code_test PRIVATE ..)
target_link_libraries(sa_qr_code_test PRIVATE
    sa::warnings
    Catch2::Catch2
    Qt6::Gui
    unofficial::nayuki-qr-code-generator::nayuki-qr-code-generator
)
add_test(NAME sa_qr_code_test COMMAND sa_qr_code_test)
set_tests_properties(sa_qr_code_test PROPERTIES
    TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;QT_PLUGIN_PATH=set:$<TARGET_FILE_DIR:Qt6::Core>/../plugins"
)

add_executable(sa_tak_link_test TakLinkTest.cpp ../TakLink.cpp ../TakLink.h ../TakStream.cpp ../TakStream.h)
set_target_properties(sa_tak_link_test PROPERTIES AUTOMOC ON)
target_include_directories(sa_tak_link_test PRIVATE ..)
target_link_libraries(sa_tak_link_test PRIVATE
    sa::core::cot
    sa::core::tak
    sa::core::pki
    sa::core::net
    sa::warnings
    Catch2::Catch2WithMain
    Qt6::Core
    Qt6::Network
    Qt6::WebSockets
)
add_test(NAME sa_tak_link_test COMMAND sa_tak_link_test)
set_tests_properties(sa_tak_link_test PROPERTIES
    TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
)

add_executable(sa_takserver_test TakServerTest.cpp ../TakStream.cpp ../TakStream.h ../TakEnrollment.cpp ../TakEnrollment.h)
set_target_properties(sa_takserver_test PROPERTIES AUTOMOC ON)
target_include_directories(sa_takserver_test PRIVATE ..)
target_link_libraries(sa_takserver_test PRIVATE
    sa::core::tak
    sa::core::pki
    sa::core::net
    sa::warnings
    Catch2::Catch2
    Qt6::Core
    Qt6::Network
)
add_test(NAME sa_takserver_test COMMAND sa_takserver_test)
set_tests_properties(sa_takserver_test PROPERTIES
    TIMEOUT 300
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    SKIP_RETURN_CODE 4
)

add_executable(sa_milsym_render_test MilSymbolsTest.cpp ../MilSymbols.cpp ../MilSymbols.h)
qt_add_resources(sa_milsym_render_test "sa_milsym_test" PREFIX "/milsym" BASE "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/milsymbol" FILES ../third_party/milsymbol/milsymbol.js)
target_include_directories(sa_milsym_render_test PRIVATE ..)
target_link_libraries(sa_milsym_render_test PRIVATE
    sa::core::milsym
    sa::warnings
    Catch2::Catch2
    Qt6::Core
    Qt6::Gui
    Qt6::Svg
    qjs
)
add_test(NAME sa_milsym_render_test COMMAND sa_milsym_render_test)
set_tests_properties(sa_milsym_render_test PROPERTIES
    TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;QT_PLUGIN_PATH=set:$<TARGET_FILE_DIR:Qt6::Core>/../plugins;QT_QPA_PLATFORM=set:offscreen"
)

add_executable(sa_tak_mesh_test TakMeshTest.cpp ../TakMesh.cpp ../TakMesh.h)
set_target_properties(sa_tak_mesh_test PROPERTIES AUTOMOC ON)
target_include_directories(sa_tak_mesh_test PRIVATE ..)
target_link_libraries(sa_tak_mesh_test PRIVATE
    sa::warnings
    Catch2::Catch2WithMain
    Qt6::Core
    Qt6::Network
)
add_test(NAME sa_tak_mesh_test COMMAND sa_tak_mesh_test)
set_tests_properties(sa_tak_mesh_test PROPERTIES
    TIMEOUT 60
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
)

add_executable(sa_mesh_radio_test MeshRadioTest.cpp ../MeshRadio.cpp ../MeshRadio.h)
set_target_properties(sa_mesh_radio_test PROPERTIES AUTOMOC ON)
target_include_directories(sa_mesh_radio_test PRIVATE ..)
target_compile_definitions(sa_mesh_radio_test PRIVATE SA_VECTORS_DIR="${SA_VECTORS_DIR}")
target_link_libraries(sa_mesh_radio_test PRIVATE
    sa::core::meshtastic
    sa::warnings
    Catch2::Catch2WithMain
    nlohmann_json::nlohmann_json
    Qt6::Core
    Qt6::Network
    Qt6::SerialPort
)
add_test(NAME sa_mesh_radio_test COMMAND sa_mesh_radio_test)
set_tests_properties(sa_mesh_radio_test PROPERTIES
    TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
)

add_executable(sa_notification_center_test NotificationCenterTest.cpp ../NotificationCenter.cpp ../NotificationCenter.h
                                             ../Icons.cpp ../Icons.h)
set_target_properties(sa_notification_center_test PROPERTIES AUTOMOC ON)
target_include_directories(sa_notification_center_test PRIVATE ..)
target_link_libraries(sa_notification_center_test PRIVATE
    sa::warnings
    Catch2::Catch2WithMain
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
)
add_test(NAME sa_notification_center_test COMMAND sa_notification_center_test)
set_tests_properties(sa_notification_center_test PROPERTIES
    TIMEOUT 60
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;QT_PLUGIN_PATH=set:$<TARGET_FILE_DIR:Qt6::Core>/../plugins"
)

add_executable(sa_ribbon_test RibbonTest.cpp ../Ribbon.cpp ../Ribbon.h ../Icons.cpp ../Icons.h ../Theme.cpp ../Theme.h)
set_target_properties(sa_ribbon_test PROPERTIES AUTOMOC ON)
target_include_directories(sa_ribbon_test PRIVATE ..)
file(GLOB SA_RIBBON_TEST_ICONS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../icons/*.svg")
qt_add_resources(sa_ribbon_test "sa_ribbon_test_icons" PREFIX "/" BASE "${CMAKE_CURRENT_SOURCE_DIR}/.." FILES
    ${SA_RIBBON_TEST_ICONS} ../fonts/AtkinsonHyperlegible-Regular.ttf)
target_link_libraries(sa_ribbon_test PRIVATE
    sa::warnings
    Catch2::Catch2WithMain
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
)
add_test(NAME sa_ribbon_test COMMAND sa_ribbon_test)
set_tests_properties(sa_ribbon_test PROPERTIES
    TIMEOUT 60
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;QT_PLUGIN_PATH=set:$<TARGET_FILE_DIR:Qt6::Core>/../plugins"
)

add_executable(sa_chrome_test ChromeTest.cpp ../CommandBar.cpp ../CommandBar.h ../Ribbon.cpp ../Ribbon.h ../SidePanel.cpp
                                ../SidePanel.h ../ChatPane.cpp ../ChatPane.h ../Icons.cpp ../Icons.h ../Theme.cpp ../Theme.h
                                ../ExternalLinks.cpp ../ExternalLinks.h
                                ../Updater.cpp ../Updater.h ../StartLocation.cpp ../StartLocation.h ../StartLocationZones.cpp
                                ../LayersPanel.cpp ../LayersPanel.h ../MapFurniture.cpp ../MapFurniture.h)
set_target_properties(sa_chrome_test PROPERTIES AUTOMOC ON)
target_include_directories(sa_chrome_test PRIVATE ..)
qt_add_resources(sa_chrome_test "sa_chrome_test_icons" PREFIX "/" BASE "${CMAKE_CURRENT_SOURCE_DIR}/.." FILES
    ${SA_RIBBON_TEST_ICONS} ../fonts/AtkinsonHyperlegible-Regular.ttf ../fonts/AtkinsonHyperlegible-Bold.ttf
    ../ui/arrow_down.svg ../ui/arrow_up.svg ../ui/check.svg ../ui/provider-google.svg ../ui/provider-microsoft.svg
    ../ui/provider-yahoo.svg ../ui/app-icon.png)
target_link_libraries(sa_chrome_test PRIVATE
    sa::warnings
    Catch2::Catch2WithMain
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
    Qt6::Network
)
add_test(NAME sa_chrome_test COMMAND sa_chrome_test)
set_tests_properties(sa_chrome_test PROPERTIES
    TIMEOUT 60
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;QT_PLUGIN_PATH=set:$<TARGET_FILE_DIR:Qt6::Core>/../plugins"
)

add_executable(sa_map_data_test MapDataTest.cpp ../MapData.cpp ../MapData.h)
set_target_properties(sa_map_data_test PROPERTIES AUTOMOC ON)
target_include_directories(sa_map_data_test PRIVATE ..)
target_link_libraries(sa_map_data_test PRIVATE sa::warnings Catch2::Catch2WithMain Qt6::Core Qt6::Network)
add_test(NAME sa_map_data_test COMMAND sa_map_data_test)
set_tests_properties(sa_map_data_test PROPERTIES
    TIMEOUT 60
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;QT_PLUGIN_PATH=set:$<TARGET_FILE_DIR:Qt6::Core>/../plugins"
)

add_executable(sa_marker_symbols_test MarkerSymbolsTest.cpp ../MarkerSymbols.cpp ../MarkerSymbols.h)
target_include_directories(sa_marker_symbols_test PRIVATE ..)
target_compile_definitions(sa_marker_symbols_test PRIVATE
    SA_TEST_BOLD_FONT="${CMAKE_CURRENT_SOURCE_DIR}/../fonts/AtkinsonHyperlegible-Bold.ttf")
file(GLOB SA_MARKER_TEST_PINS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../pins/*.svg")
qt_add_resources(sa_marker_symbols_test "sa_marker_test_pins" PREFIX "/" BASE "${CMAKE_CURRENT_SOURCE_DIR}/.." FILES
    ${SA_MARKER_TEST_PINS})
target_link_libraries(sa_marker_symbols_test PRIVATE
    sa::warnings
    Catch2::Catch2WithMain
    Qt6::Gui
    Qt6::Svg
)
add_test(NAME sa_marker_symbols_test COMMAND sa_marker_symbols_test)
set_tests_properties(sa_marker_symbols_test PROPERTIES
    TIMEOUT 60
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;QT_PLUGIN_PATH=set:$<TARGET_FILE_DIR:Qt6::Core>/../plugins"
)

add_executable(sa_mavlink_link_test MavLinkTest.cpp ../MavLink.cpp ../MavLink.h)
set_target_properties(sa_mavlink_link_test PROPERTIES AUTOMOC ON)
target_include_directories(sa_mavlink_link_test PRIVATE ..)
target_link_libraries(sa_mavlink_link_test PRIVATE
    sa::core::mavlink
    sa::warnings
    Catch2::Catch2WithMain
    Qt6::Core
    Qt6::Network
    Qt6::SerialPort
)
add_test(NAME sa_mavlink_link_test COMMAND sa_mavlink_link_test)
set_tests_properties(sa_mavlink_link_test PROPERTIES
    TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
)

add_executable(sa_uas_pane_test UasPaneTest.cpp ../UasPane.cpp ../UasPane.h ../MavLink.cpp ../MavLink.h ../ExternalLinks.cpp ../ExternalLinks.h
                                  ../Icons.cpp ../Icons.h ../Theme.cpp ../Theme.h)
set_target_properties(sa_uas_pane_test PROPERTIES AUTOMOC ON)
target_include_directories(sa_uas_pane_test PRIVATE ..)
qt_add_resources(sa_uas_pane_test "sa_uas_pane_test_icons" PREFIX "/" BASE "${CMAKE_CURRENT_SOURCE_DIR}/.." FILES
    ${SA_RIBBON_TEST_ICONS} ../fonts/AtkinsonHyperlegible-Regular.ttf)
target_link_libraries(sa_uas_pane_test PRIVATE
    sa::core::mavlink
    sa::core::cot
    sa::core::geo
    sa::warnings
    Catch2::Catch2WithMain
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
    Qt6::Network
    Qt6::SerialPort
)
add_test(NAME sa_uas_pane_test COMMAND sa_uas_pane_test)
set_tests_properties(sa_uas_pane_test PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;QT_PLUGIN_PATH=set:$<TARGET_FILE_DIR:Qt6::Core>/../plugins"
)

add_executable(sa_uas_video_test UasVideoTest.cpp ../UasVideo.cpp ../UasVideo.h ../Icons.cpp ../Icons.h ../Theme.cpp ../Theme.h)
set_target_properties(sa_uas_video_test PROPERTIES AUTOMOC ON)
target_include_directories(sa_uas_video_test PRIVATE ..)
target_compile_definitions(sa_uas_video_test PRIVATE SA_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data")
qt_add_resources(sa_uas_video_test "sa_uas_video_test_icons" PREFIX "/" BASE "${CMAKE_CURRENT_SOURCE_DIR}/.." FILES
    ${SA_RIBBON_TEST_ICONS} ../fonts/AtkinsonHyperlegible-Regular.ttf)
target_link_libraries(sa_uas_video_test PRIVATE
    sa::warnings
    Catch2::Catch2WithMain
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
    Qt6::Multimedia
)
add_test(NAME sa_uas_video_test COMMAND sa_uas_video_test)
set_tests_properties(sa_uas_video_test PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;QT_PLUGIN_PATH=set:$<TARGET_FILE_DIR:Qt6::Core>/../plugins"
)

add_executable(sa_plugin_test PluginTest.cpp ../PluginRuntime.cpp ../PluginOps.cpp ../PluginJs.h ../PluginRuntime.h ../PluginManager.cpp ../PluginManager.h
                                ../Icons.cpp ../Icons.h ../Theme.cpp ../Theme.h)
set_target_properties(sa_plugin_test PROPERTIES AUTOMOC ON)
target_include_directories(sa_plugin_test PRIVATE ..)
target_compile_definitions(sa_plugin_test PRIVATE SA_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data" SA_SDK_DIR="${CMAKE_SOURCE_DIR}/sdk")
qt_add_resources(sa_plugin_test "sa_plugin_test_icons" PREFIX "/" BASE "${CMAKE_CURRENT_SOURCE_DIR}/.." FILES
    ${SA_RIBBON_TEST_ICONS} ../fonts/AtkinsonHyperlegible-Regular.ttf)
qt_add_resources(sa_plugin_test "sa_plugin_test_sdk" PREFIX "/sdk" BASE "${CMAKE_SOURCE_DIR}/sdk" FILES
    "${CMAKE_SOURCE_DIR}/sdk/plugin-api.d.ts" "${CMAKE_SOURCE_DIR}/sdk/plugin.schema.json")
qt_add_resources(sa_plugin_test "sa_plugin_test_runtime" PREFIX "/sdk" BASE "${CMAKE_SOURCE_DIR}/sdk/runtime" FILES
    "${CMAKE_SOURCE_DIR}/sdk/runtime/plugin-runtime.js")
target_link_libraries(sa_plugin_test PRIVATE
    sa::core::plugin
    sa::core::cot
    sa::warnings
    Catch2::Catch2WithMain
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
    Qt6::Network
    Qt6::WebSockets
    Qt6::SerialPort
    qjs
    GDAL::GDAL
)
add_test(NAME sa_plugin_test COMMAND sa_plugin_test)
set_tests_properties(sa_plugin_test PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;QT_PLUGIN_PATH=set:$<TARGET_FILE_DIR:Qt6::Core>/../plugins"
)

if(UNIX AND NOT APPLE)
    find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
    foreach(target sa_chrome_test sa_uas_pane_test)
        target_link_libraries(${target} PRIVATE Qt6::GuiPrivate)
        target_compile_definitions(${target} PRIVATE SA_LAUNCH_ACTIVATION=1)
    endforeach()
endif()

if(UNIX AND NOT APPLE AND TARGET sa_desktop)
    add_test(NAME sa_app_exports_no_static_zlib
             COMMAND sh -c "! nm -D --defined-only \"$<TARGET_FILE:sa_desktop>\" | grep -E ' (inflate|inflateInit2_|inflateEnd|deflate|crc32|uncompress)$'")
endif()
