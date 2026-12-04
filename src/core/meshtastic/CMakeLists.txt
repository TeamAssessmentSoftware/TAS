find_package(ZLIB REQUIRED)

add_library(sa_core_meshtastic
    src/Meshtastic.cpp
)
add_library(sa::core::meshtastic ALIAS sa_core_meshtastic)

target_include_directories(sa_core_meshtastic PUBLIC include)
target_link_libraries(sa_core_meshtastic PRIVATE ZLIB::ZLIB sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_meshtastic_test test/MeshtasticGoldenTest.cpp)
    target_link_libraries(sa_core_meshtastic_test PRIVATE
        sa::core::meshtastic
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_meshtastic_test PRIVATE
        SA_VECTORS_DIR="${SA_VECTORS_DIR}"
    )
    catch_discover_tests(sa_core_meshtastic_test)
endif()
