add_library(sa_core_milsym
    src/Milsym.cpp
)
add_library(sa::core::milsym ALIAS sa_core_milsym)

target_include_directories(sa_core_milsym PUBLIC include)
target_link_libraries(sa_core_milsym PUBLIC sa::core::tak PRIVATE sa::core::js sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_milsym_test test/MilsymTest.cpp)
    target_link_libraries(sa_core_milsym_test PRIVATE
        sa::core::milsym
        sa::warnings
        Catch2::Catch2WithMain
    )
    catch_discover_tests(sa_core_milsym_test)
endif()
