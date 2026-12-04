# Coordinates and measuring.

add_library(sa_core_geo
    src/Utm.cpp
    src/Format.cpp
    src/Geodesy.cpp
    src/CoordParse.cpp
    src/Bounds.cpp
    src/Path.cpp
    src/Measure.cpp
    src/Sun.cpp
    src/FieldCalc.cpp
)
add_library(sa::core::geo ALIAS sa_core_geo)

target_include_directories(sa_core_geo PUBLIC include)
# Callers need the number functions too.
target_link_libraries(sa_core_geo PUBLIC sa::core::js PRIVATE sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_geo_test
        test/UtmGoldenTest.cpp
        test/FormatGoldenTest.cpp
        test/GeodesyGoldenTest.cpp
        test/CoordParseGoldenTest.cpp
        test/BoundsGoldenTest.cpp
        test/PathGoldenTest.cpp
        test/MeasureGoldenTest.cpp
        test/SunGoldenTest.cpp
        test/FieldCalcGoldenTest.cpp
    )
    target_link_libraries(sa_core_geo_test PRIVATE
        sa::core::geo
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_geo_test PRIVATE
        SA_VECTORS_DIR="${SA_VECTORS_DIR}"
    )
    catch_discover_tests(sa_core_geo_test)
endif()
