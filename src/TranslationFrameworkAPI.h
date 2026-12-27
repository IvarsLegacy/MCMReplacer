#pragma once
// In-Game Translation Framework - client API, version 1.  MIT License: copy this header into your plugin as it is.
// Spec: Skyrim-Slot\Translation-Framework-Spec.md.  Needs CommonLibSSE-NG (SKSE messaging).
//
// Soft dependency: TranslationFramework::Get() returns nullptr when the framework is not installed (or older than the
// version you ask for) - then keep working as before.  Call it at kPostLoad or later (not in SKSEPluginLoad).
//
//   static TranslationFramework::IV1* tf = nullptr;
//   void OnLang(const char* mod, const char* language, void*) { ReloadMyTexts(); RedrawMyMenu(); }   // main thread
//   ... case SKSE::MessagingInterface::kPostLoad:
//           if ((tf = TranslationFramework::Get())) tf->Register("MyMod", "My Mod", "MCM page", OnLang, nullptr);
//   ... text lookup, in this order: your own / external translation  ->  tf->Translate("MyMod", english)  ->  english
//
// Rules: every function may be called from any thread; callbacks always come on the main thread. Pointers returned by
// Translate / GetTableJson / GetLanguage / GetSetting stay valid for the whole game session: the framework never frees
// a loaded table (they are small, switching is rare), so worker threads and render threads may keep them. Mod names: ASCII letters, digits, '_' and '-'. Languages: Skyrim's spelling (GERMAN, FRENCH, ...),
// plus AUTO (settings only), ENGLISH and OFF (master switch off: Translate always returns nullptr).
#include <cstdint>

namespace TranslationFramework
{
	inline constexpr const char*   kPluginName = "TranslationFramework";
	inline constexpr std::uint32_t kRequest = 0x54465251;  // 'TFRQ': message to kPluginName, data = Request*
	inline constexpr std::uint32_t kVersion = 1;

	// language or setting for this mod changed (also once right after Register, and on OFF / back on)
	using LanguageCallback = void (*)(const char* mod, const char* language, void* user);
	// one available language: code ("GERMAN") and the name in that language ("Deutsch", from the file's _name)
	using EnumCallback = void (*)(const char* code, const char* displayName, void* user);

	class IV1
	{
	public:
		virtual std::uint32_t Version() const = 0;
		// restartParts: what of this mod changes language only after a restart, comma-separated, in English, e.g.
		// "MCM page, item names" (SkyUI $ texts, ESP/DSD texts, anything the mod cannot redraw live); nullptr/"" = all live.
		// After a switch the framework's menu shows "Restart required for: My Mod (MCM page, item names)".
		virtual bool          Register(const char* mod, const char* displayName, const char* restartParts, LanguageCallback cb, void* user) = 0;
		virtual const char*   Translate(const char* mod, const char* english) = 0;  // nullptr: no framework translation
		virtual const char*   GetLanguage(const char* mod) = 0;                     // code in effect, ENGLISH or OFF
		virtual const char*   GetSetting(const char* mod) = 0;                      // AUTO, ENGLISH or a code
		virtual bool          SetLanguage(const char* mod, const char* setting) = 0;  // mod nullptr = all mods
		virtual void          GetAvailable(const char* mod, EnumCallback cb, void* user) = 0;  // mod nullptr = any mod
		virtual const char*   GetTableJson(const char* mod) = 0;  // {"English":"translation",...} of the language in effect
		virtual bool          IsEnabled() const = 0;
		// shown next to the mod in the framework's menu, e.g. "translation.json (Spanish) has priority"; nullptr/"" clears
		virtual void          SetExternalNote(const char* mod, const char* note) = 0;
		// the restartParts given at Register ("" if none) - for other menus that switch languages through SetLanguage
		virtual const char*   GetRestartParts(const char* mod) = 0;

	protected:
		~IV1() = default;
	};

	struct Request
	{
		std::uint32_t version = kVersion;  // the version the caller wants (at least)
		void*         result = nullptr;    // filled by the framework: IV1* (or a newer interface derived from it)
	};

	// nullptr when the framework is missing or older than minVersion
	inline IV1* Get(std::uint32_t minVersion = kVersion)
	{
		Request r;
		r.version = minVersion;
		auto* msg = SKSE::GetMessagingInterface();
		if (!msg || !msg->Dispatch(kRequest, &r, sizeof(r), kPluginName) || !r.result) return nullptr;
		auto* api = static_cast<IV1*>(r.result);
		return api->Version() >= minVersion ? api : nullptr;
	}
}
