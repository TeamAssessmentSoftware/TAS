add_library(sa_core_plugin
    src/Manifest.cpp
    src/Items.cpp
)
add_library(sa::core::plugin ALIAS sa_core_plugin)

target_include_directories(sa_core_plugin PUBLIC include)
target_link_libraries(sa_core_plugin PUBLIC nlohmann_json::nlohmann_json PRIVATE sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_plugin_test test/ManifestTest.cpp test/ItemsTest.cpp)
    target_link_libraries(sa_core_plugin_test PRIVATE
        sa::core::plugin
        sa::warnings
        Catch2::Catch2WithMain
    )
    target_compile_definitions(sa_core_plugin_test PRIVATE SA_VECTORS_DIR="${SA_VECTORS_DIR}")
    catch_discover_tests(sa_core_plugin_test)
endif()
