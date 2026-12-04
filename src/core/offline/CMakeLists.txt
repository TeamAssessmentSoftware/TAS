find_package(ZLIB REQUIRED)
find_package(zlib-ng CONFIG REQUIRED)

add_library(sa_core_offline
    src/TilePlan.cpp
    src/PmTilesWriter.cpp
    src/PmTilesReader.cpp
    src/Mvt.cpp
)
add_library(sa::core::offline ALIAS sa_core_offline)

target_include_directories(sa_core_offline PUBLIC include)
target_link_libraries(sa_core_offline PRIVATE zlib-ng::zlib sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_offline_test
        test/TilePlanGoldenTest.cpp
        test/PmTilesWriterTest.cpp
        test/PmTilesReaderTest.cpp
        test/TilePlanOutlineTest.cpp
    )
    target_link_libraries(sa_core_offline_test PRIVATE
        sa::core::offline
        sa::warnings
        ZLIB::ZLIB
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_offline_test PRIVATE
        SA_VECTORS_DIR="${SA_VECTORS_DIR}"
    )
    catch_discover_tests(sa_core_offline_test)
endif()
