// Interface for another SKSE plugin that draws the menu itself (MCM Replacer - SKSE Menu Framework Bridge).
// The bridge gets the same messages the page gets ("mcm.page({...});" etc.) and sends the same actions ("sel|3").
// All calls may come from any thread; they run on the main thread.
#include "hook.h"
#include "mcm.h"
#include "view.h"

namespace
{
	using Sink = MCME::View::BridgeSink;
}

extern "C"
{
	__declspec(dllexport) int MCMR_BridgeVersion() { return 1; }

	// open a session drawn by the bridge; refused while the Prisma / Magelight menu is open
	__declspec(dllexport) void MCMR_BridgeOpen(Sink sink)
	{
		SKSE::GetTaskInterface()->AddTask([sink] {
			if (MCME::View::IsOpen()) {
				if (MCME::View::Bridged()) return;
				logger::info("bridge: menu already open in Prisma / Magelight UI");
				return;
			}
			logger::info("bridge: open");
			MCME::View::SetBridge(sink);
			MCME::Hook::Install();
			MCME::MCM::Open();
		});
	}

	__declspec(dllexport) void MCMR_BridgeAction(const char* a)
	{
		std::string s = a ? a : "";
		SKSE::GetTaskInterface()->AddTask([s] {
			if (MCME::View::Bridged()) MCME::MCM::Action(s);
		});
	}

	__declspec(dllexport) void MCMR_BridgeClose()
	{
		SKSE::GetTaskInterface()->AddTask([] {
			if (!MCME::View::Bridged()) return;
			logger::info("bridge: close");
			if (MCME::View::IsOpen()) {
				MCME::View::Hide();
				MCME::MCM::OnViewClosed();
			}
			MCME::View::SetBridge(nullptr);
		});
	}
}
