cmake_minimum_required(VERSION 3.24)

project(PlayerPortrait VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# 必須與 vcpkg triplet x64-windows-static-md 一致（動態 CRT，/MD）
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

find_package(CommonLibSSE CONFIG REQUIRED)

set(SOURCES
	src/main.cpp
	src/Settings.cpp
	src/PortraitRenderer.cpp
	src/MenuUI.cpp
)

# CommonLibSSE-NG 提供的輔助函式：自動產生 SKSE 外掛版本資訊，支援 SE / AE / VR 同一個 DLL
add_commonlibsse_plugin(${PROJECT_NAME}
	AUTHOR "you"
	SOURCES ${SOURCES}
)

target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)
# SKSEMenuFramework.h 放在 src/ 或 include/ 皆可
target_include_directories(${PROJECT_NAME} PRIVATE src include)
target_link_libraries(${PROJECT_NAME} PRIVATE d3d11.lib d3dcompiler.lib dxgi.lib)
# SKSEMenuFramework.h 使用已棄用的 <codecvt>
target_compile_definitions(${PROJECT_NAME} PRIVATE _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS)
target_compile_options(${PROJECT_NAME} PRIVATE /W4 /permissive- /Zc:preprocessor /utf-8)

# 可選：建置後自動複製到 MO2 的 mod 資料夾
if(DEFINED ENV{SKYRIM_MOD_DIR})
	add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E make_directory "$ENV{SKYRIM_MOD_DIR}/PlayerPortrait/SKSE/Plugins"
		COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:${PROJECT_NAME}> "$ENV{SKYRIM_MOD_DIR}/PlayerPortrait/SKSE/Plugins/"
		COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/dist/SKSE/Plugins/PlayerPortrait.ini" "$ENV{SKYRIM_MOD_DIR}/PlayerPortrait/SKSE/Plugins/"
	)
endif()
