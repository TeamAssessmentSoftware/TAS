find_package(GDAL CONFIG REQUIRED)
find_package(GEOS CONFIG REQUIRED)

add_library(sa_core_gis
    src/Feature.cpp
    src/Analysis.cpp
    src/OgrConvert.cpp
    src/VectorIO.cpp
    src/Geoprocess.cpp
    src/Raster.cpp
    src/Weather.cpp
    src/Conditions.cpp
)
add_library(sa::core::gis ALIAS sa_core_gis)

target_include_directories(sa_core_gis PUBLIC include)
target_link_libraries(sa_core_gis
    PUBLIC sa::core::js
    PRIVATE sa::core::geo GDAL::GDAL GEOS::geos_c nlohmann_json::nlohmann_json sa::warnings
)

set(SA_GIS_DATA "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share" CACHE INTERNAL "")

if(SA_TESTS)
    add_executable(sa_core_gis_test test/GisTest.cpp)
    target_link_libraries(sa_core_gis_test PRIVATE
        sa::core::gis
        sa::warnings
        Catch2::Catch2WithMain
        GDAL::GDAL
    )
    target_compile_definitions(sa_core_gis_test PRIVATE SA_GIS_DATA="${SA_GIS_DATA}")
    catch_discover_tests(sa_core_gis_test)

    add_executable(sa_core_conditions_test test/ConditionsGoldenTest.cpp)
    target_link_libraries(sa_core_conditions_test PRIVATE
        sa::core::gis
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_conditions_test PRIVATE SA_VECTORS_DIR="${SA_VECTORS_DIR}")
    catch_discover_tests(sa_core_conditions_test)
endif()
