cmake_minimum_required(VERSION 3.20)
project(FitomHwIF CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ─── MSVC UTF-8 オプション ──────────────────────────────────────────────────
if(MSVC)
    add_compile_options(/utf-8)
    # Boost.Asio が要求する Windows バージョン定義 (Windows 10 以降)
    add_compile_definitions(_WIN32_WINNT=0x0A00)
endif()

# ─── RE1・RE4 の FTDI の口 (include/FtdiPort.hpp) ───────────────────────────
# Windows は FTDI の D2XX。ヘッダ ftd2xx.h だけを使い、ftd2xx.dll は実行時に読み込む (リンクしない)。
# ほかは libftdi1
add_library(ftdi_backend INTERFACE)

if(WIN32)

set(FTD2XX_DIR "$ENV{FTD2XX_DIR}" CACHE PATH
    "ftd2xx.h のあるディレクトリ (FTDI の D2XX ドライバのパッケージ)")
find_path(FTD2XX_INCLUDE_DIR ftd2xx.h PATHS "${FTD2XX_DIR}" NO_DEFAULT_PATH)
if(NOT FTD2XX_INCLUDE_DIR)
    message(FATAL_ERROR
        "ftd2xx.h が見つかりません。FTDI の D2XX ドライバのパッケージを展開したディレクトリを\n"
        "  -DFTD2XX_DIR=<ディレクトリ> か環境変数 FTD2XX_DIR で渡してください。")
endif()
message(STATUS "ftd2xx.h found in ${FTD2XX_INCLUDE_DIR}")
target_include_directories(ftdi_backend INTERFACE "${FTD2XX_INCLUDE_DIR}")

else()

set(_FTDI_FOUND FALSE)

find_package(libftdi1 CONFIG QUIET)
if(libftdi1_FOUND)
    set(_FTDI_FOUND TRUE)
    message(STATUS "libftdi1 found via vcpkg (libftdi1Config.cmake)")
endif()

if(NOT _FTDI_FOUND)
    find_package(LibFTDI1 CONFIG QUIET)
    if(LibFTDI1_FOUND)
        set(_FTDI_FOUND TRUE)
        message(STATUS "libftdi1 found via system (LibFTDI1Config.cmake)")
    endif()
endif()

if(NOT _FTDI_FOUND)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FTDI REQUIRED libftdi1)
    set(LIBFTDI_INCLUDE_DIRS ${FTDI_INCLUDE_DIRS})
    set(LIBFTDI_LIBRARIES    ${FTDI_LIBRARIES})
    set(LIBFTDI_LIBRARY_DIRS ${FTDI_LIBRARY_DIRS})
    set(_FTDI_FOUND TRUE)
    message(STATUS "libftdi1 found via pkg-config")
endif()

if(NOT _FTDI_FOUND)
    message(FATAL_ERROR
        "libftdi1 が見つかりません。\n"
        "  Linux  : apt install libftdi1-dev\n"
        "  macOS  : brew install libftdi")
endif()

if(NOT TARGET libftdi1::ftdi1)
    add_library(libftdi1::ftdi1 INTERFACE IMPORTED)
    target_include_directories(libftdi1::ftdi1
        INTERFACE ${LIBFTDI_INCLUDE_DIRS})
    target_link_libraries(libftdi1::ftdi1
        INTERFACE ${LIBFTDI_LIBRARIES})
    if(LIBFTDI_LIBRARY_DIRS)
        target_link_directories(libftdi1::ftdi1
            INTERFACE ${LIBFTDI_LIBRARY_DIRS})
    endif()
endif()

# libusb-1.0 (FTDIDeviceInfo.hpp が libusb.h を使用)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(LIBUSB libusb-1.0 QUIET)
    if(LIBUSB_FOUND)
        target_include_directories(libftdi1::ftdi1
            INTERFACE ${LIBUSB_INCLUDE_DIRS})
    endif()
endif()

target_link_libraries(ftdi_backend INTERFACE libftdi1::ftdi1)

endif()

# ─── Boost の検出 ───────────────────────────────────────────────────────────
# vcpkg: vcpkg install boost-asio boost-system
# apt  : apt install libboost-dev
find_package(Boost 1.66 REQUIRED COMPONENTS system)
message(STATUS "Boost ${Boost_VERSION} found")

# ─── ヘッダオンリーライブラリ ───────────────────────────────────────────────
add_library(RE1Controller INTERFACE)
target_include_directories(RE1Controller INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(RE1Controller INTERFACE ftdi_backend)

add_library(RE4Controller INTERFACE)
target_include_directories(RE4Controller INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(RE4Controller INTERFACE ftdi_backend)

add_library(SPFMController INTERFACE)
target_include_directories(SPFMController INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(SPFMController INTERFACE Boost::system)

add_library(FTDIDeviceInfo INTERFACE)
target_include_directories(FTDIDeviceInfo INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(FTDIDeviceInfo INTERFACE ftdi_backend)

# ─── サンプル実行ファイル ───────────────────────────────────────────────────
add_executable(fitomhwif_example examples/example.cpp)
target_link_libraries(fitomhwif_example PRIVATE
    RE1Controller RE4Controller SPFMController FTDIDeviceInfo)

# ─── nlohmann/json (git submodule) ──────────────────────────────────────────
# extern/nlohmann_json/ に submodule として追加すること:
#   git submodule add https://github.com/nlohmann/json extern/nlohmann_json
#   git submodule update --init
set(NLOHMANN_JSON_SUBMODULE "${CMAKE_CURRENT_SOURCE_DIR}/extern/nlohmann_json")
if(EXISTS "${NLOHMANN_JSON_SUBMODULE}/CMakeLists.txt")
    set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
    set(JSON_Install    OFF CACHE BOOL "" FORCE)
    add_subdirectory("${NLOHMANN_JSON_SUBMODULE}" nlohmann_json EXCLUDE_FROM_ALL)
    set(_NLOHMANN_FOUND TRUE)
    message(STATUS "nlohmann/json found (submodule)")
else()
    find_package(nlohmann_json CONFIG QUIET)
    if(nlohmann_json_FOUND)
        set(_NLOHMANN_FOUND TRUE)
        message(STATUS "nlohmann/json found (system)")
    else()
        set(_NLOHMANN_FOUND FALSE)
        message(STATUS "nlohmann/json not found — "
                       "git submodule add https://github.com/nlohmann/json extern/nlohmann_json")
    endif()
endif()

# ─── fitom_hw — FITOM_X HW I/F プラグイン DLL ───────────────────────────────
# plugin_sdk/include/fitom/ に IHWPlugin.h を配置している場合:
#   cmake -B build -DFITOM_SDK_INCLUDE_DIR=path/to/plugin_sdk/include
set(FITOM_SDK_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/plugin_sdk/include"
    CACHE PATH "FITOM plugin_sdk/include ディレクトリ")

if(_NLOHMANN_FOUND)
    # ─── チップの書き込みの後の待ち (RE1・RE4・SPFM Light・MSXGCA で共有) ────
    add_library(chipwaits STATIC src/common/ChipWaits.cpp)
    target_include_directories(chipwaits PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(chipwaits PUBLIC nlohmann_json::nlohmann_json)
    set_target_properties(chipwaits PROPERTIES POSITION_INDEPENDENT_CODE ON)

    # ─── MSXGCA (MSXPLAYer Game Cartridge Adapter) ─────────────────────────
    find_package(Threads REQUIRED)
    add_library(msxgca STATIC
        src/msxgca/MSXGCACatalog.cpp
        src/msxgca/MSXGCAScript.cpp
        src/msxgca/MSXGCAController.cpp
    )
    if(WIN32)
        target_sources(msxgca PRIVATE src/msxgca/MSXGCASerialWin32.cpp)
        target_link_libraries(msxgca PUBLIC setupapi advapi32)
    else()
        target_sources(msxgca PRIVATE src/msxgca/MSXGCASerialPosix.cpp)
    endif()
    target_include_directories(msxgca PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(msxgca PUBLIC nlohmann_json::nlohmann_json Threads::Threads chipwaits)
    set_target_properties(msxgca PROPERTIES POSITION_INDEPENDENT_CODE ON)

    # ─── RE:Birth のモジュール定義 (RE1・RE4・SPFM Light) ───────────────────
    add_library(rebirth STATIC src/rebirth/RebirthModules.cpp)
    target_include_directories(rebirth PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(rebirth PUBLIC nlohmann_json::nlohmann_json chipwaits)
    set_target_properties(rebirth PROPERTIES POSITION_INDEPENDENT_CODE ON)

    add_library(fitom_hw SHARED src/HWPluginImpl.cpp)

    target_compile_definitions(fitom_hw PRIVATE FITOM_HW_PLUGIN_EXPORTS)

    target_include_directories(fitom_hw PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${FITOM_SDK_INCLUDE_DIR}
    )

    target_link_libraries(fitom_hw PRIVATE
        RE1Controller
        RE4Controller
        SPFMController
        FTDIDeviceInfo
        Boost::system
        nlohmann_json::nlohmann_json
        msxgca
        rebirth
    )

    # 定義ファイルは DLL と同じディレクトリから探せるよう、隣に置く
    add_custom_command(TARGET fitom_hw POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/msxgca_cartridges.json
                $<TARGET_FILE_DIR:fitom_hw>/msxgca_cartridges.json
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/rebirth_modules.json
                $<TARGET_FILE_DIR:fitom_hw>/rebirth_modules.json
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/chip_waits.json
                $<TARGET_FILE_DIR:fitom_hw>/chip_waits.json)

    if(MSVC)
        target_compile_options(fitom_hw PRIVATE /utf-8)
        target_compile_definitions(fitom_hw PRIVATE _WIN32_WINNT=0x0A00)
    endif()

    # Windows: vcpkg が依存 DLL を自動コピー (VCPKG_APPLOCAL_DEPS=ON)
    message(STATUS "fitom_hw ターゲットを生成します")

    # ─── 試験 ──────────────────────────────────────────────────────────────
    enable_testing()
    add_subdirectory(tests)
endif() # _NLOHMANN_FOUND
