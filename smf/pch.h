#define _SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING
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

// HUD notification: newer CommonLibSSE-NG (the Skyrim 1.7 build) moved RE::DebugNotification to RE::SendHUDMessage
#if __has_include("RE/S/SendHUDMessage.h")
#	include "RE/S/SendHUDMessage.h"
inline void Notify(const char* a_text) { RE::SendHUDMessage::ShowHUDMessage(a_text); }
#else
inline void Notify(const char* a_text) { RE::DebugNotification(a_text); }
#endif
