# The Qt application.

find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets Network Positioning SerialPort Svg WebSockets Multimedia)
find_package(unofficial-nayuki-qr-code-generator CONFIG REQUIRED)

qt_standard_project_setup()

qt_add_executable(sa_desktop
    main.cpp
    AppLog.cpp
    Resilience.cpp
    ExternalLinks.cpp
    Updater.cpp
    StartLocation.cpp
    StartLocationZones.cpp
    ChatPane.cpp
    CommandBar.cpp
    NotificationCenter.cpp
    GnssLink.cpp
    GnssAutoSearch.cpp
    SystemLocation.cpp
    HelpDialogs.cpp
    Icons.cpp
    LayersPanel.cpp
    MainWindow.cpp
    CoordinateStrip.cpp
    MainWindowMenus.cpp
    MainWindowPanels.cpp
    MainWindowTerrain.cpp
    MapCanvas.cpp
    MapsPane.cpp
    QrCode.cpp
    QrDialog.cpp
    ReceiverPanel.cpp
    KeyboardNav.cpp
    Ribbon.cpp
    SidePanel.cpp
    TileFetcher.cpp
    GoogleTiles.cpp
    MapKeys.cpp
    Theme.cpp
)

target_link_libraries(sa_desktop PRIVATE
    sa::core::geo
    sa::core::basemaps
    sa::core::gnss
    sa::core::net
    sa::map::engine
    sa::warnings
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::OpenGL
    Qt6::OpenGLWidgets
    Qt6::Network
    Qt6::Positioning
    Qt6::SerialPort
    Qt6::Svg
    unofficial::nayuki-qr-code-generator::nayuki-qr-code-generator
)

# The icons.
file(GLOB SA_ICON_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/icons/*.svg")
qt_add_resources(sa_desktop "sa_icons" PREFIX "/" BASE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${SA_ICON_FILES})
file(GLOB SA_PIN_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/pins/*.svg")
qt_add_resources(sa_desktop "sa_pins" PREFIX "/" BASE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${SA_PIN_FILES})
qt_add_resources(sa_desktop "sa_sdk" PREFIX "/sdk" BASE "${CMAKE_SOURCE_DIR}/sdk" FILES "${CMAKE_SOURCE_DIR}/sdk/plugin-api.d.ts" "${CMAKE_SOURCE_DIR}/sdk/plugin.schema.json")
qt_add_resources(sa_desktop "sa_runtime" PREFIX "/sdk" BASE "${CMAKE_SOURCE_DIR}/sdk/runtime" FILES "${CMAKE_SOURCE_DIR}/sdk/runtime/plugin-runtime.js")
qt_add_resources(sa_desktop "sa_milsym" PREFIX "/milsym" BASE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/milsymbol" FILES third_party/milsymbol/milsymbol.js)
qt_add_resources(sa_desktop "sa_data" PREFIX "/" BASE "${CMAKE_CURRENT_SOURCE_DIR}" FILES data/imagery.json data/report-templates.xml ui/arrow_down.svg ui/arrow_up.svg ui/check.svg ui/provider-google.svg ui/provider-microsoft.svg ui/provider-yahoo.svg ui/app-icon.png)
qt_add_resources(sa_desktop "sa_fonts" PREFIX "/" BASE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    fonts/AtkinsonHyperlegible-Regular.ttf
    fonts/AtkinsonHyperlegible-Bold.ttf
    fonts/AtkinsonHyperlegible-Italic.ttf)


if(WIN32)
    # Needed for the dark title bar.
    target_link_libraries(sa_desktop PRIVATE dwmapi WindowsApp)
    find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
    target_link_libraries(sa_desktop PRIVATE Qt6::GuiPrivate)
endif()

if(UNIX AND NOT APPLE)
    # Lets opened links come to the front.
    set(QT_NO_PRIVATE_MODULE_WARNING ON)
    find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
    target_link_libraries(sa_desktop PRIVATE Qt6::GuiPrivate)
    target_compile_definitions(sa_desktop PRIVATE SA_LAUNCH_ACTIVATION=1)
    # Keeps static library symbols out of the shared libraries.
    target_link_options(sa_desktop PRIVATE "LINKER:--exclude-libs,ALL")
endif()

target_compile_definitions(sa_desktop PRIVATE SA_VERSION="${PROJECT_VERSION}" SA_BUILD=${SA_BUILD})
if(WIN32)
    set(SA_ICON_FILE "${CMAKE_CURRENT_SOURCE_DIR}/app.ico")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/app.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/app.rc" @ONLY)
    target_sources(sa_desktop PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app.rc")
endif()

set_target_properties(sa_desktop PROPERTIES
    OUTPUT_NAME "${SA_EXECUTABLE}"
    WIN32_EXECUTABLE OFF
    MACOSX_BUNDLE ON
)

if(SA_ENGINE)
    find_package(GDAL CONFIG REQUIRED)
    find_package(qjs CONFIG REQUIRED)
    target_sources(sa_desktop PRIVATE EngineView.cpp GlobeView.cpp MapFurniture.cpp TacticalMarkers.cpp OverlayItems.cpp Alerts.cpp EmergencyPane.cpp CasevacPane.cpp GeofenceDialog.cpp ServerApi.cpp PackageServer.cpp DataPackagePane.cpp DataSyncPane.cpp Hashtags.cpp MainWindowPackages.cpp Reports.cpp ReportPanes.h ReportsPane.cpp ReportDetailsPane.cpp ReportDashboard.cpp DigitalPointer.cpp MapGlyphs.cpp MainWindowReports.cpp TakReplay.cpp ReplayPanes.h ReplayPane.cpp ReplayTimeline.cpp MainWindowReplay.cpp RangeTools.cpp RangePanes.h RangePanes.cpp MainWindowRange.cpp MapRadial.cpp MainWindowMap.cpp GisWorkbenchItems.cpp PointDropperPane.cpp MapLegend.cpp MeasureHud.cpp
                                    PointInfoPane.cpp WeatherFeed.cpp ProfilePanel.cpp ViewshedPane.cpp
                                    GisDocument.cpp GisMap.cpp GisLayerList.cpp GisInteractions.cpp GisTools.cpp
                                    GisWorkbench.cpp AttributeTable.cpp SymbologyPane.cpp GeoprocessingPane.cpp
                                    IdentifyPane.cpp CoordinatePane.cpp ItemPane.cpp GisWorkbenchTools.cpp PrintLayout.cpp ImageryCatalog.cpp
                                    AreaDownloader.cpp DownloadAreaPane.cpp TakLink.cpp TakStream.cpp TakEnrollment.cpp MilSymbols.cpp TakMesh.cpp MeshRadio.cpp MavLink.cpp UasPane.cpp UasVideo.cpp PluginRuntime.cpp PluginOps.cpp PluginManager.cpp PluginsPane.cpp MainWindowPlugins.cpp TeamPane.cpp AddressOverlays.cpp PlaceNames.cpp MapData.cpp ArchiveTiles.cpp CountyOverlays.cpp
                                    MapItems.cpp MarkerSymbols.cpp FederalOverlays.cpp)
    target_link_libraries(sa_desktop PRIVATE
        sa::map::cesium
        sa::core::terrain
        sa::core::gis
        sa::core::offline
        sa::core::cot
        sa::core::tak
        sa::core::datapkg
        sa::core::reports
        sa::core::replay
        sa::core::nav
        sa::core::pki
        sa::core::milsym
        sa::core::meshtastic
        sa::core::mavlink
        sa::core::style
        Qt6::WebSockets
        Qt6::Multimedia
        qjs
        sa::core::plugin
        GDAL::GDAL
    )
    target_compile_definitions(sa_desktop PRIVATE SA_FEDERAL_DRAWING_FILE="${CMAKE_SOURCE_DIR}/data/federal-drawing.json"
                                            SA_BOUNDARIES_FILE="${CMAKE_SOURCE_DIR}/data/boundaries.geojson"
                                            SA_STYLES_DIR="${CMAKE_SOURCE_DIR}/data/styles"
                                            SA_OVERLAYS_FILE="${CMAKE_SOURCE_DIR}/data/overlays.pmtiles")
    add_custom_command(TARGET sa_desktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/data/federal-drawing.json" "$<TARGET_FILE_DIR:sa_desktop>/data/federal-drawing.json"
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${CMAKE_SOURCE_DIR}/data/styles" "$<TARGET_FILE_DIR:sa_desktop>/data/styles"
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${SA_GIS_DATA}/proj" "$<TARGET_FILE_DIR:sa_desktop>/data/proj"
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${SA_GIS_DATA}/gdal" "$<TARGET_FILE_DIR:sa_desktop>/data/gdal"
        VERBATIM)
    include(FetchContent)
    FetchContent_GetProperties(cesium-native SOURCE_DIR SA_CESIUM_SOURCE)
    add_custom_command(TARGET sa_desktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} "-DOUT=$<TARGET_FILE_DIR:sa_desktop>/licenses" "-DSHARE=${SA_GIS_DATA}"
                "-DREPO=${CMAKE_SOURCE_DIR}" "-DCESIUM=${SA_CESIUM_SOURCE}" "-DPRODUCT=${SA_PRODUCT_NAME}"
                "-DQT_VERSION=${Qt6_VERSION}" -P "${CMAKE_SOURCE_DIR}/cmake/ThirdPartyNotices.cmake"
        VERBATIM)
    target_compile_definitions(sa_desktop PRIVATE SA_HAS_ENGINE=1)
    if(SA_TESTS)
        add_subdirectory(test)
    endif()
endif()

# Copies Qt's libraries beside the program.
if(WIN32)
    find_program(SA_WINDEPLOYQT windeployqt HINTS "${Qt6_DIR}/../../../bin" NO_DEFAULT_PATH)
    if(SA_WINDEPLOYQT)
        add_custom_command(TARGET sa_desktop POST_BUILD
            COMMAND "${SA_WINDEPLOYQT}" --no-translations --no-system-d3d-compiler --no-opengl-sw
                    --verbose 0 "$<TARGET_FILE:sa_desktop>"
            VERBATIM)
    endif()
endif()
