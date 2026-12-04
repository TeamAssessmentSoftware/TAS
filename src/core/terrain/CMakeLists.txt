# Viewsheds and elevation profiles.

add_library(sa_core_terrain
    src/Viewshed.cpp
    src/ElevationProfile.cpp
    src/ProfileText.cpp
    src/SlopeShading.cpp
    src/TerrainCompute.cpp
)
add_library(sa::core::terrain ALIAS sa_core_terrain)

target_include_directories(sa_core_terrain PUBLIC include)
# Needed for rounding.
target_link_libraries(sa_core_terrain PRIVATE sa::core::js sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_terrain_test
        test/ViewshedGoldenTest.cpp
        test/SlopeShadingGoldenTest.cpp
        test/ProfileTextGoldenTest.cpp
        test/SlopeLegendGoldenTest.cpp
        test/TerrainComputeGoldenTest.cpp
    )
    target_link_libraries(sa_core_terrain_test PRIVATE
        sa::core::terrain
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_terrain_test PRIVATE
        SA_VECTORS_DIR="${SA_VECTORS_DIR}"
    )
    catch_discover_tests(sa_core_terrain_test)
endif()
