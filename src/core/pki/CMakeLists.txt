find_package(OpenSSL REQUIRED)

add_library(sa_core_pki
    src/Pki.cpp
    src/Tls.cpp
)
add_library(sa::core::pki ALIAS sa_core_pki)

target_include_directories(sa_core_pki PUBLIC include)
target_link_libraries(sa_core_pki PRIVATE OpenSSL::SSL OpenSSL::Crypto sa::warnings)

if(SA_TESTS)
    add_executable(sa_core_pki_test test/PkiTest.cpp test/TlsTest.cpp)
    target_link_libraries(sa_core_pki_test PRIVATE
        sa::core::pki
        sa::warnings
        Catch2::Catch2WithMain
        nlohmann_json::nlohmann_json
        OpenSSL::Crypto
    )
    target_compile_definitions(sa_core_pki_test PRIVATE SA_VECTORS_DIR="${SA_VECTORS_DIR}")
    catch_discover_tests(sa_core_pki_test)
endif()
