cmake_minimum_required(VERSION 3.20)
project(FitomHwIF CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ─── MSVC UTF-8 オプション ──────────────────────────────────────────────────
if(MSVC)
    add_compile_options(/utf-8)
    # Boost.Asio が要求する Windows バージョン定義 (Windows 7 以降)
    add_compile_definitions(_WIN32_WINNT=0x0601)
endif()

# ─── libftdi1 の検出 (RE1Controller) ────────────────────────────────────────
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
        "  Windows: vcpkg install libftdi1\n"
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

# ─── Boost の検出 (spfm) ────────────────────────────────────────────────────
# vcpkg: vcpkg install boost-asio boost-system
# apt  : apt install libboost-dev
# 最低バージョン: 1.66
find_package(Boost 1.66 REQUIRED COMPONENTS system)
message(STATUS "Boost ${Boost_VERSION} found")

# ─── ヘッダオンリーライブラリ: RE1Controller ────────────────────────────────
add_library(RE1Controller INTERFACE)
target_include_directories(RE1Controller INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(RE1Controller INTERFACE libftdi1::ftdi1)

# ─── ヘッダオンリーライブラリ: RE4Controller ─────────────────────────────
add_library(RE4Controller INTERFACE)
target_include_directories(RE4Controller INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(RE4Controller INTERFACE libftdi1::ftdi1)

# ─── ヘッダオンリーライブラリ: SPFMController ───────────────────────────────
add_library(SPFMController INTERFACE)
target_include_directories(SPFMController INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(SPFMController INTERFACE Boost::system)

# ─── ヘッダオンリーライブラリ: FTDIDeviceInfo ───────────────────────────────
# INTERFACE ターゲットとして登録することで Visual Studio のプロジェクトに
# ファイルが表示され、インクルードパスが正しく通る
add_library(FTDIDeviceInfo INTERFACE)
target_include_directories(FTDIDeviceInfo INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(FTDIDeviceInfo INTERFACE libftdi1::ftdi1)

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
    # submodule 版: ヘッダオンリーターゲット nlohmann_json::nlohmann_json を生成
    set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
    set(JSON_Install    OFF CACHE BOOL "" FORCE)
    add_subdirectory("${NLOHMANN_JSON_SUBMODULE}" nlohmann_json EXCLUDE_FROM_ALL)
    set(_NLOHMANN_FOUND TRUE)
    message(STATUS "nlohmann/json found (submodule)")
else()
    # フォールバック: システムインストール版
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
# IHWPlugin.h を実装した共有ライブラリ。
#
# plugin_sdk/include/fitom/ に IHWPlugin.h を配置している場合は
# FITOM_SDK_INCLUDE_DIR に SDK のインクルードルートを指定すること:
#   cmake -B build -DFITOM_SDK_INCLUDE_DIR=path/to/plugin_sdk/include
#
# 未指定の場合は CMAKE_CURRENT_SOURCE_DIR (IHWPlugin.h をソースと同じ場所に置いた場合) を使う。
set(FITOM_SDK_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/plugin_sdk/include"
    CACHE PATH "FITOM plugin_sdk/include ディレクトリ")

if(_NLOHMANN_FOUND)
    add_library(fitom_hw SHARED src/HWPluginImpl.cpp)

    target_compile_definitions(fitom_hw PRIVATE FITOM_HW_PLUGIN_EXPORTS)

    target_include_directories(fitom_hw PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include   # HWControllerBase.hpp 等
        ${FITOM_SDK_INCLUDE_DIR}              # IHWPlugin.h
    )

    target_link_libraries(fitom_hw PRIVATE
        RE1Controller
        RE4Controller
        SPFMController
        FTDIDeviceInfo
        Boost::system
        nlohmann_json::nlohmann_json
    )

    if(MSVC)
        target_compile_options(fitom_hw PRIVATE /utf-8)
        target_compile_definitions(fitom_hw PRIVATE _WIN32_WINNT=0x0601)
    endif()

    # Windows: vcpkg が依存 DLL を自動コピー (VCPKG_APPLOCAL_DEPS=ON)
    message(STATUS "fitom_hw ターゲットを生成します")
endif() # _NLOHMANN_FOUND

# ─── Windows 固有: DLL のコピー ─────────────────────────────────────────────
# vcpkg の VCPKG_APPLOCAL_DEPS が ftdi1.dll / libusb-1.0.dll を自動コピーする
