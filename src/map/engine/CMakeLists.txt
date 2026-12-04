add_library(sa_map_engine INTERFACE)
add_library(sa::map::engine ALIAS sa_map_engine)

target_include_directories(sa_map_engine INTERFACE include)

if(NOT SA_ENGINE)
    return()
endif()

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/cesium.cmake")
    message(FATAL_ERROR "The map engine is not in the public source. Configure with -DSA_ENGINE=OFF.")
endif()
include(cesium.cmake)
