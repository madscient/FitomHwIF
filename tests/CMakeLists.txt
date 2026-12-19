# vcpkg を使わない Linux のビルドでは Catch2 が無いことがある。そのときは試験を飛ばす
find_package(Catch2 3 QUIET)
if(NOT Catch2_FOUND)
    message(WARNING "Catch2 3 not found: tests are not built")
    return()
endif()

add_executable(fitomhwif_tests
    fake/FakeMga.cpp
    test_msxgca.cpp
    test_plugin.cpp
    test_rebirth.cpp
    test_re1.cpp
    test_re4.cpp
    test_ftdiport.cpp
    test_chipwaits.cpp
    test_spfm.cpp
)
target_include_directories(fitomhwif_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${FITOM_SDK_INCLUDE_DIR}
)
target_compile_definitions(fitomhwif_tests PRIVATE
    FITOMHWIF_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)
target_link_libraries(fitomhwif_tests PRIVATE msxgca rebirth chipwaits fitom_hw RE1Controller RE4Controller SPFMController
                      Catch2::Catch2WithMain)
# fitom_hw.dll と同じディレクトリに置き、DLL を探せるようにする
set_target_properties(fitomhwif_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY $<TARGET_FILE_DIR:fitom_hw>
)

include(Catch)
catch_discover_tests(fitomhwif_tests)
