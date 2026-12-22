#pragma once

#pragma warning(push)
#include <RE/Skyrim.h>
#include <REL/Relocation.h>
#include <SKSE/SKSE.h>

#include <atomic>
#include <deque>
#include <format>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <spdlog/sinks/basic_file_sink.h>
#pragma warning(pop)

#undef min
#undef max

using namespace std::literals;

namespace logger = SKSE::log;
