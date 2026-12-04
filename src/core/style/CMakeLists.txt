add_library(sa_core_style
    src/VectorStyle.cpp
)
add_library(sa::core::style ALIAS sa_core_style)

target_include_directories(sa_core_style PUBLIC include)
target_link_libraries(sa_core_style
    PUBLIC nlohmann_json::nlohmann_json
    PRIVATE sa::core::js sa::warnings
)

if(SA_TESTS)
    add_executable(sa_core_style_test test/VectorStyleTest.cpp)
    target_link_libraries(sa_core_style_test PRIVATE
        sa::core::style
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_style_test PRIVATE
        SA_STYLES_DIR="${CMAKE_SOURCE_DIR}/data/styles"
    )
    catch_discover_tests(sa_core_style_test)
endif()
