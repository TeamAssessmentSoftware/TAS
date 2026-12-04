find_package(tinyxml2 CONFIG REQUIRED)
find_package(unofficial-sqlite3 CONFIG REQUIRED)

add_library(sa_core_replay
    src/Replay.cpp
)
add_library(sa::core::replay ALIAS sa_core_replay)

target_include_directories(sa_core_replay PUBLIC include)
target_link_libraries(sa_core_replay PRIVATE sa::core::js sa::core::cot sa::core::tak tinyxml2::tinyxml2 unofficial::sqlite3::sqlite3 sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_replay_test test/ReplayTest.cpp)
    target_link_libraries(sa_core_replay_test PRIVATE
        sa::core::replay
        sa::core::tak
        sa::warnings
        Catch2::Catch2WithMain
    )
    catch_discover_tests(sa_core_replay_test)
endif()
