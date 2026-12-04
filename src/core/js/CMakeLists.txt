# JavaScript number rules.

add_library(sa_core_js
    src/Number.cpp
)
add_library(sa::core::js ALIAS sa_core_js)

target_include_directories(sa_core_js PUBLIC include)
target_link_libraries(sa_core_js PRIVATE sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_js_test test/NumberGoldenTest.cpp)
    target_link_libraries(sa_core_js_test PRIVATE
        sa::core::js
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_js_test PRIVATE
        SA_VECTORS_DIR="${SA_VECTORS_DIR}"
    )
    catch_discover_tests(sa_core_js_test)
endif()
