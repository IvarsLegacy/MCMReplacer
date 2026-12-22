#include "journal.h"
#include "hook.h"
#include "mcm.h"
#include "view.h"

namespace MCME::Journal
{
	namespace
	{
		std::atomic_bool g_openAfterClose{ false };
		constexpr const char* kOrig = "MCME_SkyUIConfigPanelOpen";
		constexpr const char* kMenu = "_root.QuestJournalFader.Menu_mc";

		class OpenHandler final : public RE::GFxFunctionHandler
		{
		public:
			void Call(Params& a_params) override
			{
				// Shift held: SkyUI's own panel, as without this mod (way out if a mod page does not work here)
				if (View::ShiftHeld() || (::GetAsyncKeyState(VK_SHIFT) & 0x8000)) {
					RE::GFxValue mc;
					if (a_params.movie && a_params.movie->GetVariable(&mc, kMenu) && mc.IsObject() && mc.HasMember(kOrig)) {
						logger::info("journal: Mod Configuration with Shift - SkyUI panel");
						mc.Invoke(kOrig);
						return;
					}
				}
				logger::info("journal: Mod Configuration chosen - opening MCM Replacer");
				g_openAfterClose = true;
				SKSE::GetTaskInterface()->AddTask([] {
					if (auto q = RE::UIMessageQueue::GetSingleton()) q->AddMessage(RE::JournalMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
				});
			}
		};

		void Patch()
		{
			auto ui = RE::UI::GetSingleton();
			auto menu = ui ? ui->GetMenu(RE::JournalMenu::MENU_NAME) : nullptr;
			auto movie = menu ? menu->uiMovie : nullptr;
			if (!movie || !View::Available()) return;  // no Prisma UI view: SkyUI's panel stays
			static RE::GPtr<OpenHandler> handler(new OpenHandler());
			static bool logged = false;
			for (const char* path : { kMenu }) {
				RE::GFxValue mc;
				if (!movie->GetVariable(&mc, path) || !mc.IsObject()) {
					if (!logged) logger::warn("journal: {} not found", path);
					continue;
				}
				RE::GFxValue fn;
				movie->CreateFunction(&fn, handler.get());
				const bool had = mc.HasMember("ConfigPanelOpen");
				if (had && !mc.HasMember(kOrig)) {
					RE::GFxValue orig;
					if (mc.GetMember("ConfigPanelOpen", &orig)) mc.SetMember(kOrig, orig);
				}
				const bool ok = mc.SetMember("ConfigPanelOpen", fn);
				if (!logged) logger::info("journal: {}.ConfigPanelOpen replaced (existed {}, ok {})", path, had, ok);
			}
			logged = true;
		}

		class MenuSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* ev, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				if (!ev || ev->menuName != RE::JournalMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
				if (ev->opening) {
					SKSE::GetTaskInterface()->AddTask([] { Patch(); });
				} else if (g_openAfterClose.exchange(false)) {
					SKSE::GetTaskInterface()->AddTask([] {
						Hook::Install();
						MCM::Open();
					});
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void Init()
	{
		static MenuSink sink;
		if (auto ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(&sink);
	}
}
