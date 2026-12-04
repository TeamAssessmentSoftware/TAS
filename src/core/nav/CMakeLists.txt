add_library(sa_core_nav
    src/Nav.cpp
)
add_library(sa::core::nav ALIAS sa_core_nav)

target_include_directories(sa_core_nav PUBLIC include)
target_link_libraries(sa_core_nav PRIVATE sa::core::js sa::core::geo sa::core::tak sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_nav_test test/NavTest.cpp)
    target_link_libraries(sa_core_nav_test PRIVATE
        sa::core::nav
        sa::warnings
        Catch2::Catch2WithMain
    )
    catch_discover_tests(sa_core_nav_test)
endif()
