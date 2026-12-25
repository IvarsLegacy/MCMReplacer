// The menu page, shown by Prisma UI or Magelight UI (same page; Magelight gets it by its absolute path). The page draws
// everything itself and reports user actions through mcmAction("verb|arg|...").
// Host: Prisma UI if installed, else Magelight UI; Data\SKSE\Plugins\MCMReplacer.ini "UIHost=prisma|magelight" picks one.
// Esc / gamepad B are forwarded as mcm.nav('back') so the page can close an open dialog first. While a keymap option
// waits for a key, the next key press is caught here (DirectInput scan codes, like SkyUI).
#include "view.h"
#include "PrismaUI_API.h"
#include "MagelightUI_API.h"

#include <charconv>
#include <fstream>
#include "mcm.h"

namespace MCME::View
{
	namespace
	{
		namespace ML = MAGELIGHT_API;
		PRISMA_UI_API::IVPrismaUI1* g_prisma = nullptr;
		PrismaView                  g_view = 0;
		const ML::MagelightApi4*    g_ml = nullptr;
		ML::ModId                   g_mlMod = 0;
		ML::ViewId                  g_mlView = 0;
		std::atomic_bool            g_ready{ false };
		std::atomic_bool            g_open{ false };
		std::atomic_bool            g_capture{ false };
		std::atomic_bool            g_boxHidden{ false };  // stepped aside for a game message box (MessageBoxMenu)
		std::atomic_bool            g_shift{ false };      // a Shift key is held (game input)
		std::atomic<BridgeSink>     g_bridge{ nullptr };   // SKSE Menu Framework bridge draws the menu

		bool HasView() { return (g_prisma && g_view) || (g_ml && g_mlView); }
		void HostShow(bool focus)
		{
			if (g_prisma) {
				g_prisma->Show(g_view);
				if (focus) g_prisma->Focus(g_view, true);
			} else if (g_ml) {
				g_ml->ShowView(g_mlView, true);
				g_ml->InvokeJS(g_mlView, "if (window.mcm) window.mcm.ml = true;");  // the page catches keys itself (key dialog, Esc, T)
				if (focus) {
					const auto r = g_ml->RequestUIMode(g_mlView, ML::kUIModeFlagPause);
					if (r != ML::Result::Ok) logger::warn("Magelight UI refused the menu ({}): {}", static_cast<int>(r), g_ml->GetLastErrorMessage(g_mlMod));
				}
			}
		}
		void HostHide()
		{
			if (g_prisma) {
				g_prisma->Unfocus(g_view);
				g_prisma->Hide(g_view);
			} else if (g_ml) {
				if (g_ml->GetUIModeOwner() == g_mlMod) g_ml->ReleaseUIMode(g_mlMod);
				g_ml->ShowView(g_mlView, false);
			}
		}
		void HostInvoke(const char* js)
		{
			if (g_prisma) g_prisma->Invoke(g_view, js);
			else if (g_ml) g_ml->InvokeJS(g_mlView, js);
		}

		// A mod may open a real game message box (Debug.MessageBox) from its page. Prisma draws above every game menu,
		// so the box would sit hidden behind the view and could not be answered: step aside while it is open.
		class BoxSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* ev, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				if (!ev || ev->menuName != RE::MessageBoxMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
				const bool opening = ev->opening;
				SKSE::GetTaskInterface()->AddTask([opening] {
					if (!HasView() || g_bridge) return;
					if (opening) {
						if (g_open && !g_boxHidden.exchange(true)) {
							HostHide();
							logger::info("message box open - view steps aside");
						}
					} else if (g_boxHidden.exchange(false) && g_open) {
						auto ui = RE::UI::GetSingleton();
						if (ui && ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME)) {
							g_boxHidden = true;  // the next box is already up
							return;
						}
						HostShow(true);
						logger::info("message box closed - view back");
					}
				});
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		void OnDomReady(PrismaView v)
		{
			if (g_prisma) g_prisma->Hide(v);
			g_ready = true;
			logger::info("view ready");
		}

		void OnAction(const char* arg)
		{
			std::string s = arg ? arg : "";
			SKSE::GetTaskInterface()->AddTask([s] { MCM::Action(s); });
		}

		// Magelight calls page listeners on its render thread inside the frame, where SKSE's AddTask can hang: copy the
		// text and let Magelight run it on the game thread
		void OnMlAction(ML::ViewId, const char* arg, void*)
		{
			auto* s = new std::string(arg ? arg : "");
			if (g_ml->PostGameTask([](void* u) { std::unique_ptr<std::string> a(static_cast<std::string*>(u)); MCM::Action(*a); }, s) != ML::Result::Ok) delete s;
		}

		void OnMlEvent(const ML::EventData* e, void*)  // game thread
		{
			if (!e || (e->view && e->view != g_mlView)) return;
			switch (e->type) {
			case ML::Event::ViewDomReady:
				g_ready = true;
				logger::info("view ready (Magelight UI)");
				break;
			case ML::Event::ViewLoadFailed:
				logger::error("Magelight UI could not load the menu: {}", e->detail ? e->detail : "");
				break;
			case ML::Event::UIModeExited:
			case ML::Event::UIModeRefused:
				// not our own close or a message box: a load, the host's toggle key or another mod took over - close cleanly
				if (g_open && !g_boxHidden) {
					logger::info("Magelight UI ended the menu's UI mode - menu closed");
					MCM::Action("close");
				}
				break;
			case ML::Event::ConsoleMessage:
				if (e->x >= 2) logger::warn("page error: {}", e->detail ? e->detail : "");
				break;
			case ML::Event::RenderDead:
				logger::error("Magelight UI turned itself off for this session");
				break;
			default: break;
			}
		}

		// Data\SKSE\Plugins\MCMReplacer.ini: UIHost = auto | prisma | magelight
		// Data\SKSE\Plugins\MCMReplacer.ini: "key=value", spaces and case ignored
		std::string IniValue(std::string_view key, std::string def)
		{
			std::ifstream f("Data/SKSE/Plugins/MCMReplacer.ini");
			std::string   l, v = std::move(def), want = std::string(key) + "=";
			while (std::getline(f, l)) {
				std::string k;
				for (char ch : l)
					if (!std::isspace(static_cast<unsigned char>(ch))) k += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
				if (k.rfind(want, 0) == 0) v = k.substr(want.size());
			}
			return v;
		}
		std::string HostChoice() { return IniValue("uihost", "auto"); }

		// Pixels per mouse wheel notch (24.12.: players found the hosts' default too slow). ScrollStep= in the INI.
		int ScrollStep()
		{
			int v = 120;
			const auto s = IniValue("scrollstep", "");
			std::from_chars(s.data(), s.data() + s.size(), v);
			return std::clamp(v, 20, 600);
		}

		bool InitMagelight()
		{
			g_ml = ML::RequestApi4();
			if (!g_ml) return false;
			if (g_ml->hostVersionNumber < ML::PackVersion(1, 0, 0)) {
				logger::warn("Magelight UI {} is too old (needs 1.0.0)", g_ml->hostVersion ? g_ml->hostVersion : "?");
				g_ml = nullptr;
				return false;
			}
			ML::ModDesc md{};
			md.size = sizeof(md);
			md.modId = "MCMReplacer";
			md.displayName = "MCM Replacer";
			md.modVersion = ML::PackVersion(1, 0, 1);
			md.minHostVersion = ML::PackVersion(1, 0, 0);
			md.callbackThread = ML::CallbackThread::GameThread;
			md.onEvent = OnMlEvent;
			if (g_ml->RegisterMod(&md, &g_mlMod) != ML::Result::Ok) {
				logger::warn("Magelight UI did not register the menu: {}", g_ml->GetLastErrorMessage(g_mlMod));
				g_ml = nullptr;
				return false;
			}
			wchar_t exe[MAX_PATH]{};
			GetModuleFileNameW(nullptr, exe, MAX_PATH);
			const auto page = (std::filesystem::path(exe).parent_path() / L"Data" / L"PrismaUI" / L"views" / L"MCMReplacer" / L"index.html").u8string();
			ML::ViewDesc vd{};
			vd.size = sizeof(vd);
			vd.name = "menu";
			vd.htmlPath = reinterpret_cast<const char*>(page.c_str());
			vd.fullscreen = true;
			vd.startVisible = false;
			vd.layer = ML::Layer::Panel;
			if (const auto r = g_ml->CreateViewEx(g_mlMod, &vd, &g_mlView); r != ML::Result::Ok) {
				logger::error("Magelight UI could not create the menu ({}): {}", static_cast<int>(r), g_ml->GetLastErrorMessage(g_mlMod));
				g_ml = nullptr;
				return false;
			}
			g_ml->RegisterJSListenerEx(g_mlView, "mcmAction", OnMlAction, nullptr);
			g_ml->SetEscapeCapture(g_mlView, true);  // Escape goes to the page (closes a dialog first, then the menu)
			if (g_ml->hostVersionNumber >= ML::PackVersion(0, 28, 0) && g_ml->SetScrollStep) g_ml->SetScrollStep(g_mlView, ScrollStep());
			logger::info("MCM Replacer runs on Magelight UI {}", g_ml->hostVersion ? g_ml->hostVersion : "?");
			return true;
		}

		// controller: buttons and the left stick become mcm.pad('<name>'); held directions repeat
		std::int32_t WaitKey()
		{
			auto cm = RE::ControlMap::GetSingleton();
			const auto k = cm ? cm->GetMappedKey("Wait", RE::INPUT_DEVICE::kKeyboard) : 0xFFu;
			return k == 0xFFu || k == 0 ? 0x14 : static_cast<std::int32_t>(k);  // T
		}

		const char* PadName(std::uint32_t code)
		{
			switch (code) {
			case 0x0001: return "up";
			case 0x0002: return "down";
			case 0x0004: return "left";
			case 0x0008: return "right";
			case 0x0010: return "start";
			case 0x0020: return "back";
			case 0x0100: return "lb";
			case 0x0200: return "rb";
			case 0x1000: return "a";
			case 0x2000: return "b";
			case 0x4000: return "x";
			case 0x8000: return "y";
			case 0x0009: return "lt";
			case 0x000A: return "rt";
			default: return nullptr;
			}
		}

		void Pad(RE::ButtonEvent* b)
		{
			const auto  code = b->GetIDCode();
			const char* name = PadName(code);
			if (!name || !b->IsPressed()) return;
			const bool dir = code <= 0x0008 || code == 0x0100 || code == 0x0200;
			static std::uint32_t lastCode = 0;
			static float         nextAt = 0.0f;
			const float          held = b->HeldDuration();
			if (b->IsDown()) {
				lastCode = code;
				nextAt = 0.38f;
			} else {
				if (!dir || code != lastCode || held < nextAt) return;  // repeat only held directions
				nextAt = held + 0.075f;
			}
			Js(std::format("mcm.pad('{}');", name));
		}

		void Stick(float x, float y)
		{
			using C = std::chrono::steady_clock;
			static const char*    last = nullptr;
			static C::time_point next;
			const char*           dir = nullptr;
			if (std::fabs(x) > 0.55f || std::fabs(y) > 0.55f) dir = std::fabs(y) >= std::fabs(x) ? (y > 0 ? "up" : "down") : (x > 0 ? "right" : "left");
			const auto now = C::now();
			if (dir != last) {
				last = dir;
				if (!dir) return;
				next = now + std::chrono::milliseconds(380);
			} else if (!dir || now < next) {
				return;
			} else {
				next = now + std::chrono::milliseconds(75);
			}
			Js(std::format("mcm.pad('{}');", dir));
		}

		class Input : public RE::BSTEventSink<RE::InputEvent*>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* ev, RE::BSTEventSource<RE::InputEvent*>*) override
			{
				if (!ev) return RE::BSEventNotifyControl::kContinue;
				// Shift state from the game's own input (works with remappers and injected input), for the pause menu entry
				for (auto e = *ev; e; e = e->next)
					if (auto b = e->AsButtonEvent(); b && b->GetDevice() == RE::INPUT_DEVICE::kKeyboard && (b->GetIDCode() == 0x2A || b->GetIDCode() == 0x36)) {
						if (b->IsDown()) g_shift = true;
						else if (b->IsUp()) g_shift = false;
					}
				if (!g_open || g_bridge) return RE::BSEventNotifyControl::kContinue;  // the bridge reads its own input
				for (auto e = *ev; e; e = e->next) {
					if (!g_capture) {
						if (auto t = e->AsThumbstickEvent(); t && t->IsLeft()) {
							Stick(t->xValue, t->yValue);
							continue;
						}
						if (auto b = e->AsButtonEvent(); b && b->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
							Pad(b);
							continue;
						}
					}
					auto b = e->AsButtonEvent();
					if (!b || !b->IsDown()) continue;
					const auto code = static_cast<std::int32_t>(b->GetIDCode());
					const auto dev = b->GetDevice();
					// the left mouse button clicks the key dialog's buttons (Cancel, Unmap key): never bound as a key
					if (g_capture && dev == RE::INPUT_DEVICE::kMouse && code == 0) continue;
					if (g_capture) {
						std::int32_t key = -1;
						if (dev == RE::INPUT_DEVICE::kKeyboard) key = code;
						else if (dev == RE::INPUT_DEVICE::kMouse) key = 256 + code;
						else if (dev == RE::INPUT_DEVICE::kGamepad) {
							// SkyUI / SKSE gamepad key codes start at 266
							static const std::pair<std::uint32_t, std::int32_t> pad[] = { { 0x0001, 266 }, { 0x0002, 267 }, { 0x0004, 268 }, { 0x0008, 269 }, { 0x0010, 270 }, { 0x0020, 271 }, { 0x0040, 272 },
								{ 0x0080, 273 }, { 0x0100, 274 }, { 0x0200, 275 }, { 0x1000, 276 }, { 0x2000, 277 }, { 0x4000, 278 }, { 0x8000, 279 }, { 0x0009, 280 }, { 0x000A, 281 } };
							for (auto& [c, k] : pad)
								if (static_cast<std::uint32_t>(code) == c) key = k;
						}
						if (key == 1 || key == 271) {  // Esc or the controller's Back button cancels
							g_capture = false;
							Js("mcm.keyCanceled();");
							SKSE::GetTaskInterface()->AddTask([] { MCM::Action("keycancel"); });
						} else if (key >= 0) {
							g_capture = false;
							Js(std::format("mcm.keyCaptured({});", key));
							SKSE::GetTaskInterface()->AddTask([key] { MCM::KeyCaptured(key); });
						}
						continue;
					}
					if (dev == RE::INPUT_DEVICE::kKeyboard && code == 1 && !g_ml) Js("mcm.nav('back');");  // Magelight: the page gets Escape itself
					// SkyUI unmaps the key option under the cursor with the Wait key (T); Magelight: the page catches it
					if (dev == RE::INPUT_DEVICE::kKeyboard && !g_ml && code == WaitKey()) Js("mcm.nav('unmap');");
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void Init()
	{
		// the SKSE Menu Framework edition ships without the page: then the pause menu keeps SkyUI's panel and only the
		// bridge draws the menu, even with Prisma UI or Magelight UI installed
		std::error_code ec;
		if (!std::filesystem::exists("Data/PrismaUI/views/MCMReplacer/index.html", ec)) {
			logger::info("no menu page installed (Data\\PrismaUI\\views\\MCMReplacer) - menu only through SKSE Menu Framework");
			return;
		}
		const auto host = HostChoice();
		if (host != "magelight")
			g_prisma = static_cast<PRISMA_UI_API::IVPrismaUI1*>(PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1));
		if (g_prisma) {
			g_view = g_prisma->CreateView("MCMReplacer/index.html", OnDomReady);
			g_prisma->Hide(g_view);
			g_prisma->RegisterJSListener(g_view, "mcmAction", OnAction);
			const int was = g_prisma->GetScrollingPixelSize(g_view);
			g_prisma->SetScrollingPixelSize(g_view, ScrollStep());
			logger::info("MCM Replacer runs on Prisma UI (scroll step {} -> {} px)", was, ScrollStep());
		} else if (host == "prisma" || !InitMagelight()) {
			logger::error("{} - MCM Replacer has no view", host == "prisma" ? "UIHost=prisma, but Prisma UI is not installed" : "neither Prisma UI nor Magelight UI is installed");
			return;
		}
		static Input input;
		static BoxSink box;
		if (auto ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(&box);
		if (auto mgr = RE::BSInputDeviceManager::GetSingleton()) mgr->AddEventSink(&input);
	}

	bool Available() { return g_bridge || (HasView() && g_ready); }
	bool Bridged() { return g_bridge != nullptr; }
	void SetBridge(BridgeSink sink) { g_bridge = sink; }
	bool IsOpen() { return g_open; }
	bool ShiftHeld() { return g_shift; }

	void Show()
	{
		if (!Available()) return;
		g_open = true;
		g_boxHidden = false;
		if (g_bridge) return;
		HostInvoke(std::format("mcm.unmapKey = {}; mcm.open();", WaitKey()).c_str());
		HostShow(true);
	}

	void Hide()
	{
		if (!g_open.exchange(false)) return;
		g_capture = false;
		g_boxHidden = false;
		if (HasView() && !g_bridge) HostHide();
	}

	void Js(const std::string& js)
	{
		if (auto b = g_bridge.load()) {
			b(js.c_str());
			return;
		}
		if (!HasView()) return;
		if (g_ml) {
			g_ml->InvokeJS(g_mlView, js.c_str());  // Magelight takes it from any thread
			return;
		}
		SKSE::GetTaskInterface()->AddTask([js] {
			if (g_prisma && g_view) g_prisma->Invoke(g_view, js.c_str());
		});
	}

	void CaptureKey(bool on) { g_capture = on; }
}
