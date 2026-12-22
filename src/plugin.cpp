// MCM Replacer: fast settings menu for all SkyUI MCMs, drawn with Prisma UI.
// Open: Papyrus MCMReplacer.Open() or pause menu > Mod Configuration. Log: My Games\...\SKSE\MCMReplacer.log
#include "hook.h"
#include "journal.h"
#include "mcm.h"
#include "view.h"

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

	bool RegisterFuncs(RE::BSScript::IVirtualMachine* vm)
	{
		vm->RegisterFunction("Open", "MCMReplacer", Open);
		vm->RegisterFunction("Test", "MCMReplacer", Test);
		return true;
	}

	void OnMessage(SKSE::MessagingInterface::Message* m)
	{
		switch (m->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			// the UI watcher is installed on the first Open() only, never while a game loads
			MCME::View::Init();
			MCME::Journal::Init();
			MCME::MCM::InitEvents();
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			if (MCME::View::IsOpen()) MCME::View::Hide();
			// drops every queued call; restore (saved game) or start profile (new game) runs after SKICP_configManagerReady
			MCME::MCM::OnGameLoading(m->type == SKSE::MessagingInterface::kNewGame);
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
