// MCM Replacer: fast settings menu for all SkyUI MCMs, drawn with Prisma UI.
// Open: Papyrus MCMReplacer.Open() or pause menu > Mod Configuration. Log: My Games\...\SKSE\MCMReplacer.log
#include "hook.h"
#include "journal.h"
#include "mcm.h"
#include "view.h"
#include "RisaMenuIntegrationAPI.h"

namespace
{
	void SetupLog()
	{
		auto path = SKSE::log::log_directory();
		if (!path) return;
		*path /= "MCMReplacer.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log = std::make_shared<spdlog::logger>("MCME", sink);
		log->set_pattern("[%H:%M:%S.%e] [%l] %v");
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);
		spdlog::set_default_logger(log);
	}

	void Open(RE::StaticFunctionTag*)
	{
		SKSE::GetTaskInterface()->AddTask([] {
			MCME::Hook::Install();  // first open: game is loaded, scripts are idle
			MCME::MCM::Open();
		});
	}

	// DevBench tests: MCMReplacer.Test("modname|Star Hideout"), "page|0", "sel|2", "slider|3", "list", "close"
	void Test(RE::StaticFunctionTag*, RE::BSFixedString a)
	{
		std::string s = a.c_str() ? a.c_str() : "";
		SKSE::GetTaskInterface()->AddTask([s] { MCME::MCM::TestAction(s); });
	}

	// Risa's All In One Menu (optional): a launcher button that opens this menu. MCM Replacer has no hotkey of its
	// own (it opens from the pause menu), so SetHotkeyEnabled has nothing to switch.
	bool RisaOpen(void*)
	{
		if (!MCME::View::Available() || MCME::View::Bridged()) return false;  // no Prisma/Magelight page, or the SKSE Menu Framework Edition draws it
		auto ui = RE::UI::GetSingleton();
		if (!RE::PlayerCharacter::GetSingleton() || !ui || ui->IsMenuOpen(RE::MainMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) return false;
		Open(nullptr);
		return true;
	}
	void RisaClose(void*)
	{
		SKSE::GetTaskInterface()->AddTask([] {
			if (MCME::View::IsOpen()) MCME::MCM::Action("close");
		});
	}
	bool RisaIsOpen(void*) { return MCME::View::IsOpen(); }
	void RisaHotkey(void*, bool) {}

	void RegisterWithRisa()
	{
		const HMODULE module = GetModuleHandleW(L"RisaAllInOneMenu.dll");
		if (!module) return;
		const auto getApi = reinterpret_cast<RisaMenuIntegrationAPI::GetInterfaceFn>(GetProcAddress(module, "RisaAllInOneMenu_GetIntegrationAPI"));
		const auto* api = getApi ? getApi(RisaMenuIntegrationAPI::kInterfaceVersion) : nullptr;
		if (!api || !api->RegisterMenu) {
			logger::info("Risa's All In One Menu found, but no integration API");
			return;
		}
		RisaMenuIntegrationAPI::MenuRegistrationV1 menu;
		menu.menuId = "LencevioX.MCMReplacer";
		menu.displayName = "Mod Configuration";
		menu.iconCodepoint = 0xf1de;  // Font Awesome "sliders"
		menu.nativeHotkeyLabel = "Pause menu";
		menu.OpenMenu = RisaOpen;
		menu.CloseMenu = RisaClose;
		menu.IsMenuOpen = RisaIsOpen;
		menu.SetHotkeyEnabled = RisaHotkey;
		const auto r = api->RegisterMenu(&menu);
		logger::info("Risa's All In One Menu: launcher button {}", r == RisaMenuIntegrationAPI::Registration_Success ? std::string("added") : std::format("failed ({})", static_cast<std::uint32_t>(r)));
	}

	bool RegisterFuncs(RE::BSScript::IVirtualMachine* vm)
	{
		vm->RegisterFunction("Open", "MCMReplacer", Open);
		vm->RegisterFunction("Test", "MCMReplacer", Test);
		return true;
	}

	void OnMessage(SKSE::MessagingInterface::Message* m)
	{
		switch (m->type) {
		case SKSE::MessagingInterface::kPostLoad:
			RegisterWithRisa();
			break;
		case SKSE::MessagingInterface::kDataLoaded:
			// the UI watcher is installed on the first Open() only, never while a game loads
			MCME::View::Init();
			MCME::Journal::Init();
			MCME::MCM::InitEvents();
			MCME::MCM::LanguageInit(true);
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
			MCME::MCM::LanguageInit(false);
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			if (MCME::View::IsOpen()) MCME::View::Hide();
			// drops every queued call; restore (saved game) or start profile (new game) runs after SKICP_configManagerReady
			MCME::MCM::OnGameLoading(m->type == SKSE::MessagingInterface::kNewGame);
			if (m->type == SKSE::MessagingInterface::kNewGame) MCME::MCM::LanguageInit(false);
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* skse)
{
	SKSE::Init(skse);
	SetupLog();
	logger::info("MCM Replacer {}", SKSE::PluginDeclaration::GetSingleton()->GetVersion().string("."));
	SKSE::GetPapyrusInterface()->Register(RegisterFuncs);
	SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
	return true;
}
