find_package(tinyxml2 CONFIG REQUIRED)

add_library(sa_core_tak
    src/Alerts.cpp
    src/Event.cpp
    src/Proto.cpp
)
add_library(sa::core::tak ALIAS sa_core_tak)

target_include_directories(sa_core_tak PUBLIC include)
target_link_libraries(sa_core_tak PRIVATE tinyxml2::tinyxml2 sa::core::js sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_tak_test test/TakProtoTest.cpp test/TakProtoGoldenTest.cpp test/AlertsTest.cpp)
    target_link_libraries(sa_core_tak_test PRIVATE
        sa::core::tak
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_tak_test PRIVATE SA_VECTORS_DIR="${SA_VECTORS_DIR}")
    catch_discover_tests(sa_core_tak_test)
endif()
