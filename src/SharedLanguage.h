#pragma once
// Shared language setting for MCM Replacer, Heartbound and Legende (and any other SKSE plugin).
// Spec: C:\Users\brand\Documents\Skyrim-Slot\Gemeinsame-Uebersetzung.md. Header-only, needs CommonLibSSE-NG.
// MIT License - copy it freely into your own plugin (it is not covered by MCM Replacer's GPL).
//
//   Setting file : <My Games>\Skyrim Special Edition\SKSE\Language.txt  (SKSE::log::log_directory())
//                  one word: AUTO (default, also when missing), ENGLISH, GERMAN, FRENCH, ...  (case ignored)
//                  or OFF: the player switched the shared system off - behave exactly as without it (your own
//                  language choice, English as the default, external translation files as before)
//                  only MCM Replacer writes it; readable at SKSEPluginLoad already
//   Change event : SKSE messaging from plugin "MCMReplacer", type SharedLanguage::kMessageType ('LANG'),
//                  data = the setting as a null-terminated UTF-8 string ("AUTO", "ENGLISH", "OFF", "GERMAN", ...),
//                  always on the main thread. Sent on a change, once at kDataLoaded, after every load / new game.
//   Papyrus      : ModEvent "MCMR_LanguageChanged", strArg = the setting (on a change only)
//
// Receive:
//   SKSE::GetMessagingInterface()->RegisterListener(SharedLanguage::kSender, [](SKSE::MessagingInterface::Message* m) {
//       if (m && m->type == SharedLanguage::kMessageType && m->data) ApplyLanguage(static_cast<const char*>(m->data));
//   });
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>

namespace SharedLanguage
{
	inline constexpr std::uint32_t kMessageType = 0x4C414E47;  // 'LANG'
	inline constexpr const char*   kSender = "MCMReplacer";
	inline constexpr const char*   kModEvent = "MCMR_LanguageChanged";
	inline constexpr const char*   kAuto = "AUTO";
	inline constexpr const char*   kEnglish = "ENGLISH";
	inline constexpr const char*   kOff = "OFF";  // shared system switched off: ignore the setting, work as before

	// upper case, spaces and a UTF-8 BOM trimmed; empty -> AUTO
	inline std::string Normalize(std::string s)
	{
		if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF && static_cast<unsigned char>(s[1]) == 0xBB && static_cast<unsigned char>(s[2]) == 0xBF) s.erase(0, 3);
		auto sp = [](unsigned char c) { return std::isspace(c) != 0; };
		while (!s.empty() && sp(static_cast<unsigned char>(s.back()))) s.pop_back();
		size_t i = 0;
		while (i < s.size() && sp(static_cast<unsigned char>(s[i]))) ++i;
		s.erase(0, i);
		std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
		return s.empty() ? std::string(kAuto) : s;
	}

	inline std::filesystem::path SettingPath()
	{
		auto d = SKSE::log::log_directory();
		return d ? *d / "Language.txt" : std::filesystem::path("Language.txt");
	}

	// "AUTO" (also when the file is missing), "ENGLISH", "OFF" or a language like "GERMAN"
	inline std::string ReadSetting()
	{
		std::ifstream f(SettingPath(), std::ios::binary);
		std::string   s;
		if (f) std::getline(f, s);
		return Normalize(s);
	}
}
