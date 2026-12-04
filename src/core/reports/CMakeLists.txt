add_library(sa_core_reports
    src/Report.cpp
)
add_library(sa::core::reports ALIAS sa_core_reports)

target_include_directories(sa_core_reports PUBLIC include)
target_link_libraries(sa_core_reports PRIVATE sa::core::js sa::core::tak sa::core::datapkg sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_reports_test test/ReportTest.cpp)
    target_link_libraries(sa_core_reports_test PRIVATE
        sa::core::reports
        sa::warnings
        Catch2::Catch2WithMain
    )
    catch_discover_tests(sa_core_reports_test)
endif()
