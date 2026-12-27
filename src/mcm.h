#pragma once
// MCM Replacer: drives the mods' own SKI_ConfigBase scripts (OpenConfig, SetPage, SelectOption, ...) from the
// Prisma UI view. The scripts keep talking to "UI.*" for the SkyUI journal; hook.cpp watches those calls while the
// view is open, so option updates, dialog data and message boxes end up here.

namespace MCME
{
	// one UI.* call of a config script, already filtered to the SkyUI config panel
	struct UiCall
	{
		std::string              fn;      // SetInt, SetFloat, SetString, Invoke, InvokeString, InvokeIntA, InvokeStringA
		std::string              target;  // without "_root.ConfigPanelFader.configPanel"
		std::int32_t             i = 0;
		float                    f = 0.0f;
		std::string              s;
		std::vector<std::int32_t> ia;
		std::vector<std::string> sa;
		const void*              caller = nullptr;  // script object that made the call (the mod's config object)
	};

	namespace MCM
	{
		bool SessionActive();                 // any thread
		void OnUiCall(const UiCall& c);       // Papyrus VM thread
		// MCM Helper: a mod set the entries of one of its menus from its script (MCM_ConfigBase.SetMenuOptions); any thread
		void OnHelperMenuOptions(const void* config, const std::string& id, std::vector<std::string> options);

		void Open();                          // main thread: scan configs, show the view
		void OnViewClosed();                  // main thread: CloseConfig on the active mod
		void Action(const std::string& a);    // main thread: command from the view
		void KeyCaptured(std::int32_t code);  // main thread: key for a keymap option
		void TestAction(const std::string& a);  // main thread: like Action, plus "modname|<name>" (DevBench tests)

		// saved settings / profiles (store.h holds the files)
		void InitEvents();                      // kDataLoaded: listen for SKICP_configManagerReady
		void OnGameLoading(bool newGame);       // kPreLoadGame / kNewGame: drop calls into the old game, arm auto restore
		void StartAutoRestore(bool manual);     // main thread
		void StartDump(const std::string& profile);
		void StartProfileLoad(const std::string& profile);
		void SendProfiles();
		void LanguageInit(bool firstTime);      // kDataLoaded (true) / after a load or new game: tell the other plugins the language
	}
}
