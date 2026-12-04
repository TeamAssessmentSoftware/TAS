find_package(tinyxml2 CONFIG REQUIRED)

add_library(sa_core_cot
    src/Cot.cpp
)
add_library(sa::core::cot ALIAS sa_core_cot)

target_include_directories(sa_core_cot PUBLIC include)
target_link_libraries(sa_core_cot PRIVATE tinyxml2::tinyxml2 sa::core::js sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_cot_test test/CotGoldenTest.cpp)
    target_link_libraries(sa_core_cot_test PRIVATE
        sa::core::cot
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_cot_test PRIVATE
        SA_VECTORS_DIR="${SA_VECTORS_DIR}"
    )
    catch_discover_tests(sa_core_cot_test)
endif()
