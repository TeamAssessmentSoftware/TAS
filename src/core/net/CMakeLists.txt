# Rules for storing responses.

add_library(sa_core_net
    src/CachePolicy.cpp
    src/Certificates.cpp
    src/Http.cpp
)
add_library(sa::core::net ALIAS sa_core_net)

target_include_directories(sa_core_net PUBLIC include)
target_link_libraries(sa_core_net PRIVATE sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_net_test test/CachePolicyGoldenTest.cpp test/CertificatesTest.cpp test/HttpTest.cpp)
    target_link_libraries(sa_core_net_test PRIVATE
        sa::core::net
        sa::core::basemaps
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
    )
    target_compile_definitions(sa_core_net_test PRIVATE
        SA_VECTORS_DIR="${SA_VECTORS_DIR}"
    )
    catch_discover_tests(sa_core_net_test)
endif()
