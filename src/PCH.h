#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include "RE/Skyrim.h"
#include "SKSE/SKSE.h"

#include <Windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <DirectXMath.h>
#include <wrl/client.h>

#include <spdlog/sinks/basic_file_sink.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cfloat>
#include <chrono>
#include <cstring>
#include <filesystem>  // SKSEMenuFramework.h 使用 std::filesystem 但未自行 include
#include <format>
#include <string>
#include <unordered_map>
#include <vector>

using namespace std::literals;

namespace logger = SKSE::log;

template <class T>
using ComPtr = Microsoft::WRL::ComPtr<T>;
