find_package(zlib-ng CONFIG REQUIRED)

add_library(sa_core_datapkg
    src/Zip.cpp
    src/DataPackage.cpp
    src/ConnectionPackage.cpp
)
add_library(sa::core::datapkg ALIAS sa_core_datapkg)

target_include_directories(sa_core_datapkg PUBLIC include)
target_link_libraries(sa_core_datapkg PUBLIC sa::core::tak PRIVATE zlib-ng::zlib sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_datapkg_test test/DataPackageTest.cpp test/ConnectionPackageTest.cpp)
    target_link_libraries(sa_core_datapkg_test PRIVATE
        sa::core::datapkg
        sa::warnings
        Catch2::Catch2WithMain
    )
    catch_discover_tests(sa_core_datapkg_test)
endif()
