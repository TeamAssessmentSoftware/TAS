cmake_minimum_required(VERSION 3.24)

project(sa-desktop
    VERSION 0.1.10
    DESCRIPTION "Desktop situational-awareness client"
    LANGUAGES CXX)

set(SA_BUILD 11)
set(SA_PRODUCT_NAME "TAS")
set(SA_PRODUCT_SHORT "TAS")
set(SA_EXECUTABLE "tas")
set(SA_EARLIER_SHORT "WinTAS")
set(SA_EARLIER_EXECUTABLE "wintas")
set(SA_ORGANIZATION "Team Assessment Software")
set(SA_API_URL "https://tas-services.pages.dev" CACHE STRING "Host of the tile and relay APIs the data layers use")
set(SA_SITE_URL "https://tas-services.pages.dev" CACHE STRING "Host of the approximate-location lookup used on first launch")
set(SA_UPDATE_URL "" CACHE STRING "Own release server the updater checks; empty means the GitHub releases")
set(SA_RELEASES_REPO "TeamAssessmentSoftware/TAS" CACHE STRING "GitHub repository whose releases the updater installs")
configure_file(cmake/Product.h.in "${CMAKE_BINARY_DIR}/generated/Product.h" @ONLY)
include_directories("${CMAKE_BINARY_DIR}/generated")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

option(SA_ENGINE "Build the Cesium Native implementation behind MapFacade" OFF)
option(SA_APP "Build the Qt application shell" OFF)
option(SA_TESTS "Build the test suites" ON)
option(SA_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)

include(cmake/Warnings.cmake)

if(SA_TESTS)
    enable_testing()
    find_package(Catch2 3 REQUIRED)
    find_package(nlohmann_json CONFIG REQUIRED)
    include(Catch)

    find_program(SA_NODE node)
    if(SA_NODE AND EXISTS "${CMAKE_SOURCE_DIR}/sdk/plugins/meshtastic")
        add_test(NAME "Meshtastic plugin: codec, radio session and TAK bridge"
                 COMMAND "${SA_NODE}" --test --test-force-exit
                         "${CMAKE_SOURCE_DIR}/tests/js/meshtastic-plugin.test.mjs"
                         "${CMAKE_SOURCE_DIR}/tests/js/meshtastic-plugin-host.test.mjs")
    endif()

    # Tells the tests where the recorded results are.
    set(SA_VECTORS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tests/vectors")
endif()

add_subdirectory(src/core/js)
add_subdirectory(src/core/geo)
add_subdirectory(src/core/nmea)
add_subdirectory(src/core/gnss)
add_subdirectory(src/core/basemaps)
add_subdirectory(src/core/net)
add_subdirectory(src/core/terrain)
add_subdirectory(src/core/offline)
add_subdirectory(src/core/cot)
add_subdirectory(src/core/tak)
add_subdirectory(src/core/datapkg)
add_subdirectory(src/core/reports)
add_subdirectory(src/core/replay)
add_subdirectory(src/core/nav)
add_subdirectory(src/core/pki)
add_subdirectory(src/core/milsym)
add_subdirectory(src/core/meshtastic)
add_subdirectory(src/core/mavlink)
add_subdirectory(src/core/plugin)
add_subdirectory(src/core/gis)
add_subdirectory(src/core/style)

add_subdirectory(src/map/engine)

if(SA_APP)
    add_subdirectory(src/app)
endif()

if(NOT SA_ENGINE AND NOT SA_APP)
    message(STATUS "core only - no Qt and no map engine")
endif()

message(STATUS "")
message(STATUS "${SA_PRODUCT_NAME} ${PROJECT_VERSION}")
message(STATUS "  engine ......... ${SA_ENGINE}")
message(STATUS "  app ............ ${SA_APP}")
message(STATUS "  tests .......... ${SA_TESTS}")
message(STATUS "  warnings=errors  ${SA_WARNINGS_AS_ERRORS}")
message(STATUS "")
