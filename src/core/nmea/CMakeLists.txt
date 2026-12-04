# Decodes NMEA 0183.

add_library(sa_core_nmea
    src/Nmea.cpp
    src/Decoder.cpp
)
add_library(sa::core::nmea ALIAS sa_core_nmea)

target_include_directories(sa_core_nmea PUBLIC include)
target_link_libraries(sa_core_nmea PRIVATE sa::core::js sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_nmea_test
        test/NmeaGoldenTest.cpp
        test/NmeaFailClosedTest.cpp
    )
    target_link_libraries(sa_core_nmea_test PRIVATE
        sa::core::nmea
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_nmea_test PRIVATE
        SA_VECTORS_DIR="${SA_VECTORS_DIR}"
    )
    catch_discover_tests(sa_core_nmea_test)
endif()
