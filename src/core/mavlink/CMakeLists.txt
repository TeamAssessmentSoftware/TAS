add_library(sa_core_mavlink
    src/Mavlink.cpp
    src/Geometry.cpp
)
add_library(sa::core::mavlink ALIAS sa_core_mavlink)

target_include_directories(sa_core_mavlink PUBLIC include)
target_link_libraries(sa_core_mavlink PRIVATE sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_mavlink_test test/MavlinkGoldenTest.cpp)
    target_link_libraries(sa_core_mavlink_test PRIVATE
        sa::core::mavlink
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_mavlink_test PRIVATE
        SA_VECTORS_DIR="${SA_VECTORS_DIR}"
    )
    catch_discover_tests(sa_core_mavlink_test)
endif()
