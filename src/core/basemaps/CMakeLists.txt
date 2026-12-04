# The basemap catalog.

add_library(sa_core_basemaps
    src/Basemap.cpp
    src/RasterDpi.cpp
    src/MapLanguage.cpp
    src/ArcgisExport.cpp
    src/FederalLayers.cpp
)
add_library(sa::core::basemaps ALIAS sa_core_basemaps)

target_include_directories(sa_core_basemaps PUBLIC include)
# Needed for number formatting.
target_link_libraries(sa_core_basemaps PRIVATE sa::core::js sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_basemaps_test
        test/BasemapTest.cpp
        test/RasterDpiGoldenTest.cpp
        test/MapLanguageGoldenTest.cpp
        test/ArcgisExportGoldenTest.cpp
        test/FederalLayersTest.cpp
    )
    target_link_libraries(sa_core_basemaps_test PRIVATE
        sa::core::basemaps
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_basemaps_test PRIVATE
        SA_VECTORS_DIR="${SA_VECTORS_DIR}"
    )
    catch_discover_tests(sa_core_basemaps_test)
endif()
