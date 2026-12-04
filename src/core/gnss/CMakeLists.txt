# External GNSS receivers.

add_library(sa_core_gnss
    src/ExternalFeed.cpp
    src/BaudSweep.cpp
)
add_library(sa::core::gnss ALIAS sa_core_gnss)

target_include_directories(sa_core_gnss PUBLIC include)
# The headers use NMEA types.
target_link_libraries(sa_core_gnss PUBLIC sa::core::nmea PRIVATE sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_gnss_test test/ExternalGnssGoldenTest.cpp)
    target_link_libraries(sa_core_gnss_test PRIVATE
        sa::core::gnss
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_gnss_test PRIVATE
        SA_VECTORS_DIR="${SA_VECTORS_DIR}"
    )
    catch_discover_tests(sa_core_gnss_test)
endif()
