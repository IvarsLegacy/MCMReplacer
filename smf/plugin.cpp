// MCM Replacer - SKSE Menu Framework Bridge: shows every SkyUI MCM inside SKSE Menu Framework.
// MCM Replacer does the work (talks to the MCM scripts, saves and restores settings); this plugin only draws.
// It gets the same messages MCM Replacer sends its own page ("mcm.page({...});") and sends the same actions ("sel|3").
#include "SKSEMenuFramework.h"
#include "../src/PolyglotAPI.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <unordered_map>

using json = nlohmann::json;
using namespace ImGuiMCP;

namespace
{
	// ---------- MCM Replacer interface ----------
	using Sink = void (*)(const char*);
	struct Api
	{
		int (*version)() = nullptr;
		void (*open)(Sink) = nullptr;
		void (*action)(const char*) = nullptr;
		void (*close)() = nullptr;
		bool ok() const { return version && open && action && close; }
	} g_api;

	void FindApi()
	{
		auto m = GetModuleHandleW(L"MCMReplacer.dll");
		if (!m) return;
		g_api.version = reinterpret_cast<int (*)()>(GetProcAddress(m, "MCMR_BridgeVersion"));
		g_api.open = reinterpret_cast<void (*)(Sink)>(GetProcAddress(m, "MCMR_BridgeOpen"));
		g_api.action = reinterpret_cast<void (*)(const char*)>(GetProcAddress(m, "MCMR_BridgeAction"));
		g_api.close = reinterpret_cast<void (*)()>(GetProcAddress(m, "MCMR_BridgeClose"));
	}

	void Act(const std::string& a)
	{
		if (g_api.ok()) g_api.action(a.c_str());
	}

	// messages from MCM Replacer, any thread; read once per frame by the render thread
	std::mutex              g_inLock;
	std::deque<std::string> g_in;
	void __cdecl            OnMessage(const char* js)
	{
		std::scoped_lock l(g_inLock);
		g_in.emplace_back(js ? js : "");
	}

	// ---------- own texts: Polyglot (optional), same language row and file as MCM Replacer ("MCMReplacer") ----------
	// The SKSE Menu Framework font has no typographic quotes (U+201A, U+2018/2019, U+201C/201D/201E): they show as "?".
	// Replaced by plain quotes (the GERMAN.txt is shared with the Prisma UI page, which shows them fine).
	void PlainQuotes(std::string& s)
	{
		for (size_t p = 0; (p = s.find("\xE2\x80", p)) != std::string::npos;) {
			const unsigned char k = p + 2 < s.size() ? static_cast<unsigned char>(s[p + 2]) : 0;
			if (k == 0x9C || k == 0x9D || k == 0x9E) s.replace(p, 3, "\"");
			else if (k == 0x98 || k == 0x99 || k == 0x9A) s.replace(p, 3, "'");
			else p += 3;
		}
	}
	Polyglot::IV1* g_pg = nullptr;
	const char*    T(const char* en)
	{
		if (!g_pg) return en;
		auto r = g_pg->Translate("MCMReplacer", en);
		if (!r || !*r) return en;
		if (!std::strstr(r, "\xE2\x80")) return r;
		static std::unordered_map<std::string, std::string> cache;  // node-based: c_str() stays valid
		auto [it, added] = cache.try_emplace(r, r);
		if (added) PlainQuotes(it->second);
		return it->second.c_str();
	}
	template <class... A>
	std::string TF(const char* en, A&&... a)
	{
		try {
			return std::vformat(T(en), std::make_format_args(a...));
		} catch (...) {
			return std::vformat(en, std::make_format_args(a...));
		}
	}

	// ---------- text ----------
	std::string Plain(std::string s)
	{
		if (s.find('<') != std::string::npos) {
			std::string o;
			for (size_t i = 0; i < s.size(); ++i) {
				if (s[i] == '<') {
					auto e = s.find('>', i);
					if (e == std::string::npos) break;
					auto tag = s.substr(i + 1, e - i - 1);
					std::transform(tag.begin(), tag.end(), tag.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
					if (tag.rfind("br", 0) == 0) o += ' ';
					i = e;
				} else
					o += s[i];
			}
			static const std::pair<const char*, const char*> ent[] = { { "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&apos;", "'" }, { "&#39;", "'" }, { "&nbsp;", " " }, { "&amp;", "&" } };
			for (auto& [a, b] : ent)
				for (size_t p; (p = o.find(a)) != std::string::npos;) o.replace(p, std::strlen(a), b);
			s = o;
		}
		PlainQuotes(s);
		return s;
	}
	std::string Tr(const std::string& raw)  // like the page's tr(): no tags, "$Some_Key" -> "Some Key"
	{
		auto s = Plain(raw);
		for (size_t p; (p = s.find("\\n")) != std::string::npos;) s.replace(p, 2, "\n");  // SkyUI info texts use a written \n
		if (!s.empty() && s[0] == '$') {
			s.erase(0, 1);
			std::replace(s.begin(), s.end(), '_', ' ');
		}
		return s;
	}
	std::string Fmt(const std::string& f, float n)  // slider value format "{1} %"
	{
		std::string s = Tr(f.empty() ? "{0}" : f), o;
		for (size_t i = 0; i < s.size(); ++i) {
			if (s[i] == '{' && i + 2 < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1])) && s[i + 2] == '}') {
				o += std::format("{:.{}f}", n, s[i + 1] - '0');
				i += 2;
			} else
				o += s[i];
		}
		return o;
	}
	int Decimals(const std::string& f)
	{
		auto p = f.find('{');
		return p != std::string::npos && p + 1 < f.size() && std::isdigit(static_cast<unsigned char>(f[p + 1])) ? f[p + 1] - '0' : 0;
	}
	const std::unordered_map<int, const char*> kKeys = {
#include "keys.inc"
	};
	std::string KeyName(float k)
	{
		const int c = static_cast<int>(std::lround(k));
		if (c < 0) return "-";
		if (c >= 100000 && c <= 9999999) return T("Virtual key");  // Beyond VirtualKey's own codes (VK001 ...)
		auto it = kKeys.find(c);
		return it != kKeys.end() ? it->second : TF("Key {0}", c);
	}

	// ---------- state (render thread only) ----------
	enum { kEmpty = 0, kHeader, kText, kToggle, kSlider, kMenu, kColor, kKeymap, kInput };
	enum { kDisabled = 1, kHidden = 2, kUnmap = 4 };
	struct Mod
	{
		int         id = 0, pin = -1, saved = 0, btn = 0;
		char        bmode = 'a';
		std::string name, alias, shown;
		bool        hidden = false, excl = false;
	};
	struct Opt
	{
		int         type = 0, flags = 0;
		std::string text, str;
		float       num = 0;
	};
	struct Dialog
	{
		enum Kind { kNone, kSlider, kMenu, kInput, kColor, kKey, kMsg, kConfirm, kRename, kOffer } kind = kNone;
		int                      idx = -1;
		float                    val = 0, def = 0, min = 0, max = 1, step = 1;
		std::string              fmt, msg, ok, cancel, action;
		std::vector<std::string> list;
		int                      sel = -1, defSel = -1;
		char                     buf[512]{};
		float                    col[3]{};
		bool                     shown = false;
	};

	bool                     g_opened = false;  // session with MCM Replacer running
	std::vector<Mod>         g_mods;
	int                      g_cur = -1;
	bool                     g_hasPage = false, g_busy = false;
	int                      g_pageIdx = -1, g_autoPage = -1, g_hl = -1;
	std::vector<std::string> g_pages;
	std::string              g_title, g_info, g_status;
	std::vector<Opt>         g_opts;
	Dialog                   g_dlg;
	char                     g_search[128]{};
	constexpr int            kProf = -2;  // g_cur: the Profiles & Saving page
	bool                     g_showHidden = false;
	struct
	{
		std::vector<std::string> list;
		int                      mods = 0, n = 0;
		std::string              start;
		char                     smode = 'q';
		char                     name[128]{};
		std::vector<std::pair<std::string, bool>> gone;  // removed mods with saved settings: name, also in the start profile
	} g_prof;
	std::atomic<int>         g_keyWait{ 0 };     // 1 = waiting for a key to bind
	std::atomic<int>         g_keyGot{ -2 };     // the key caught by the input callback, -1 = canceled
	std::atomic<bool>        g_unmapReq{ false };  // Wait key (T) or the controller's Back button: unmap the key option under the cursor
	SKSEMenuFramework::Model::InputEvent* g_input = nullptr;

	Mod* FindMod(int id)
	{
		for (auto& m : g_mods)
			if (m.id == id) return &m;
		return nullptr;
	}

	void Reset()
	{
		g_mods.clear();
		g_cur = -1;
		g_hasPage = g_busy = false;
		g_pageIdx = g_autoPage = g_hl = -1;
		g_pages.clear();
		g_opts.clear();
		g_title.clear();
		g_info.clear();
		g_status.clear();
		g_dlg = {};
		g_keyWait = 0;
	}

	void SelectMod(int id, bool send)
	{
		g_cur = id;
		g_hasPage = false;
		g_busy = true;
		g_opts.clear();
		g_pages.clear();
		g_info.clear();
		g_hl = -1;
		g_dlg = {};
		if (send) Act(std::format("mod|{}", id));
	}

	// "mcm.name(args);" -> name and the arguments as one JSON array
	void Handle(const std::string& js)
	{
		if (js.rfind("mcm.", 0) != 0) return;
		const auto open = js.find('(');
		const auto close = js.rfind(')');
		if (open == std::string::npos || close == std::string::npos || close < open) return;
		const auto name = js.substr(4, open - 4);
		auto args = json::parse("[" + js.substr(open + 1, close - open - 1) + "]", nullptr, false);
		if (args.is_discarded()) {
			if (name == "runInfo") {  // a few status lines use 'single quotes'
				auto a = js.find('\''), b = js.rfind('\'');
				if (a != std::string::npos && b > a) g_status = js.substr(a + 1, b - a - 1);
			}
			return;
		}
		auto num = [&](size_t i) { return i < args.size() && args[i].is_number() ? args[i].get<float>() : 0.0f; };
		auto str = [&](size_t i) { return i < args.size() && args[i].is_string() ? args[i].get<std::string>() : std::string(); };
		if (name == "mods") {
			g_mods.clear();
			for (auto& m : args[0]) {
				Mod x;
				x.id = m.value("id", 0);
				x.name = m.value("name", "");
				x.alias = m.value("alias", "");
				x.pin = m.value("pin", -1);
				x.saved = m.value("saved", 0);
				x.hidden = m.value("hidden", false);
				x.excl = m.value("excl", false);
				x.btn = m.value("btn", 0);
				auto bm = m.value("bmode", std::string("a"));
				x.bmode = bm.empty() ? 'a' : bm[0];
				x.shown = x.alias.empty() ? Tr(x.name) : x.alias;
				g_mods.push_back(std::move(x));
			}
			g_cur = -1;
		} else if (name == "selectMod") {
			SelectMod(static_cast<int>(num(0)), false);
		} else if (name == "page") {
			auto& p = args[0];
			if (p.value("mod", -1) != g_cur) return;
			g_pageIdx = p.value("pageIdx", -1);
			g_title = Tr(p.value("title", ""));
			g_pages.clear();
			for (auto& s : p["pages"]) g_pages.push_back(Tr(s.get<std::string>()));
			g_opts.clear();
			bool any = false;
			for (auto& o : p["opts"]) {
				Opt x{ o[0].get<int>(), o[1].get<int>(), o[2].get<std::string>(), o[3].get<std::string>(), o[4].get<float>() };
				any = any || x.type > kHeader;
				g_opts.push_back(std::move(x));
			}
			g_hasPage = true;
			g_busy = false;
			if (p.value("resetCursor", false)) g_hl = -1;
			// like the page: a mod with pages starts on its (mostly empty) title page, go to its first page instead
			if (g_pageIdx < 0 && !g_pages.empty() && !any && g_autoPage != g_cur) {
				g_autoPage = g_cur;
				g_busy = true;
				Act("page|0");
			} else if (g_pageIdx >= 0)
				g_autoPage = g_cur;
		} else if (name == "info") {
			g_info = Tr(str(0));
		} else if (name == "saved") {
			if (auto m = FindMod(static_cast<int>(num(0)))) m->saved = static_cast<int>(num(1));
		} else if (name == "modState") {
			if (auto m = FindMod(static_cast<int>(num(0)))) {
				m->saved = static_cast<int>(num(1));
				m->excl = args.size() > 2 && args[2].is_boolean() && args[2].get<bool>();
			}
		} else if (name == "hidden") {
			if (auto m = FindMod(static_cast<int>(num(0)))) m->hidden = args.size() > 1 && args[1].is_boolean() && args[1].get<bool>();
		} else if (name == "list") {
			for (auto& e : args[0])
				if (auto m = FindMod(e[0].get<int>())) {
					m->pin = e[1].get<int>();
					m->alias = e[2].get<std::string>();
					m->shown = m->alias.empty() ? Tr(m->name) : m->alias;
				}
		} else if (name == "btnState") {
			if (auto m = FindMod(static_cast<int>(num(0)))) {
				m->saved = static_cast<int>(num(1));
				m->btn = static_cast<int>(num(2));
				auto bm = str(3);
				m->bmode = bm.empty() ? 'a' : bm[0];
			}
		} else if (name == "profiles") {
			g_prof.list.clear();
			for (auto& s : args[0]) g_prof.list.push_back(s.get<std::string>());
			g_prof.mods = static_cast<int>(num(1));
			g_prof.n = static_cast<int>(num(2));
			g_prof.start = str(3);
			auto sm = str(4);
			g_prof.smode = sm.empty() ? 'q' : sm[0];
			g_prof.gone.clear();
			if (args.size() > 5 && args[5].is_array())  // MCM Replacer 1.0.9 or newer
				for (auto& g : args[5]) g_prof.gone.emplace_back(g[0].get<std::string>(), g[1].get<bool>());
		} else if (name == "startOffer") {
			std::string t = std::string(args[0].size() == 1 ? T("This mod seems to wait for its start button:") : T("These mods seem to wait for their start button:")) + "\n";
			for (auto& x : args[0]) {
				auto v = Tr(x[2].get<std::string>());
				t += "  - " + Tr(x[0].get<std::string>()) + "  (" + Tr(x[1].get<std::string>()) + (v.empty() ? "" : ": " + v) + ")\n";
			}
			t += "\n";
			t += T("Press them now? \"Never ask\": you start them yourself when you want.");
			g_dlg = {};
			g_dlg.kind = Dialog::kOffer;
			g_dlg.msg = t;
		} else if (name == "runInfo" || name == "stuck") {
			g_status = Tr(str(0));
		} else if (name == "slider") {
			g_dlg = {};
			g_dlg.kind = Dialog::kSlider;
			g_dlg.idx = static_cast<int>(num(0));
			g_dlg.val = num(1);
			g_dlg.def = num(2);
			g_dlg.min = num(3);
			g_dlg.max = num(4);
			g_dlg.step = num(5) > 0 ? num(5) : 1.0f;
			g_dlg.fmt = str(6);
		} else if (name == "menu") {
			g_dlg = {};
			g_dlg.kind = Dialog::kMenu;
			g_dlg.idx = static_cast<int>(num(0));
			for (auto& s : args[1]) g_dlg.list.push_back(Tr(s.get<std::string>()));
			g_dlg.sel = static_cast<int>(num(2));
			g_dlg.defSel = static_cast<int>(num(3));
		} else if (name == "input") {
			g_dlg = {};
			g_dlg.kind = Dialog::kInput;
			g_dlg.idx = static_cast<int>(num(0));
			strncpy_s(g_dlg.buf, Plain(str(1)).c_str(), _TRUNCATE);
		} else if (name == "color") {
			g_dlg = {};
			g_dlg.kind = Dialog::kColor;
			g_dlg.idx = static_cast<int>(num(0));
			const int c = static_cast<int>(num(1)), d = static_cast<int>(num(2));
			g_dlg.col[0] = ((c >> 16) & 255) / 255.0f;
			g_dlg.col[1] = ((c >> 8) & 255) / 255.0f;
			g_dlg.col[2] = (c & 255) / 255.0f;
			g_dlg.defSel = d;
		} else if (name == "message") {
			g_dlg = {};
			g_dlg.kind = Dialog::kMsg;
			g_dlg.msg = Tr(str(0));
			g_dlg.ok = Tr(str(1));
			g_dlg.cancel = Tr(str(2));
		}
	}

	void Drain()
	{
		std::deque<std::string> in;
		{
			std::scoped_lock l(g_inLock);
			in.swap(g_in);
		}
		for (auto& js : in) Handle(js);
	}

	// ---------- key capture: the next key press while the key dialog is open ----------
	bool __stdcall OnInput(RE::InputEvent* ev)
	{
		if (!g_keyWait) {
			// SkyUI unmaps the key option under the cursor with the Wait key (T) or the controller's Back button
			for (auto e = ev; e; e = e->next) {
				auto b = e->AsButtonEvent();
				if (!b || !b->IsDown()) continue;
				const auto code = b->GetIDCode();
				if (b->GetDevice() == RE::INPUT_DEVICE::kGamepad && code == 0x0020) g_unmapReq = true;
				if (b->GetDevice() == RE::INPUT_DEVICE::kKeyboard) {
					auto      cm = RE::ControlMap::GetSingleton();
					auto      wait = cm ? cm->GetMappedKey("Wait", RE::INPUT_DEVICE::kKeyboard) : 0xFFu;
					if (wait == 0xFFu || wait == 0) wait = 0x14;  // T
					if (code == wait && !GetIO()->WantTextInput) g_unmapReq = true;
				}
			}
			return false;
		}
		bool lmb = false;
		for (auto e = ev; e; e = e->next) {
			auto b = e->AsButtonEvent();
			if (!b) continue;
			// the left mouse button clicks the dialog's buttons (Cancel, Unbind): never bound as a key
			if (b->GetDevice() == RE::INPUT_DEVICE::kMouse && b->GetIDCode() == 0) {
				lmb = true;
				continue;
			}
			if (!b->IsDown()) continue;
			const auto code = static_cast<std::int32_t>(b->GetIDCode());
			int        key = -1;
			switch (b->GetDevice()) {
			case RE::INPUT_DEVICE::kKeyboard: key = code; break;
			case RE::INPUT_DEVICE::kMouse: key = 256 + code; break;
			case RE::INPUT_DEVICE::kGamepad:
				{
					// SkyUI / SKSE gamepad key codes start at 266
					static const std::pair<std::uint32_t, int> pad[] = { { 0x0001, 266 }, { 0x0002, 267 }, { 0x0004, 268 }, { 0x0008, 269 }, { 0x0010, 270 }, { 0x0020, 271 },
						{ 0x0040, 272 }, { 0x0080, 273 }, { 0x0100, 274 }, { 0x0200, 275 }, { 0x1000, 276 }, { 0x2000, 277 }, { 0x4000, 278 }, { 0x8000, 279 }, { 0x0009, 280 }, { 0x000A, 281 } };
					for (auto& [c, k] : pad)
						if (static_cast<std::uint32_t>(code) == c) key = k;
					break;
				}
			default: break;
			}
			if (key < 0) continue;
			g_keyWait = 0;
			g_keyGot = (key == 1 || key == 271) ? -1 : key;  // Esc or the controller's Back button cancels
			return true;
		}
		return !lmb;  // nothing else reaches the menu while it waits, only the left mouse button for the dialog's buttons
	}

	// ---------- drawing ----------
	void OptRow(int i)
	{
		if (i >= static_cast<int>(g_opts.size())) return;
		const auto& o = g_opts[i];
		if (o.type == kEmpty || (o.flags & kHidden)) return;
		const auto text = Tr(o.text);
		if (o.type == kHeader) {
			SeparatorText(text.empty() ? " " : text.c_str());
			return;
		}
		PushID(i);
		const bool dis = (o.flags & kDisabled) != 0;
		if (dis) BeginDisabled(true);
		std::string value;
		switch (o.type) {
		case kText: case kMenu: case kInput: value = Tr(o.str); break;
		case kSlider: value = Fmt(o.str, o.num); break;
		case kKeymap: value = KeyName(o.num); break;
		default: break;
		}
		const float x0 = GetCursorPosX(), w = GetContentRegionAvail().x;
		bool clicked = false;
		if (o.type == kToggle) {
			bool v = o.num != 0;
			clicked = Checkbox(text.c_str(), &v);
		} else {
			clicked = Selectable(text.empty() ? " " : text.c_str());
		}
		const bool hovered = IsItemHovered();
		const bool right = IsItemClicked(1);
		if (o.type == kColor) {
			const int c = static_cast<int>(o.num);
			SameLine();
			SetCursorPosX(x0 + w - GetFrameHeight());
			ColorButton("##c", ImVec4(((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f, 1.0f), 0, ImVec2(GetFrameHeight(), GetFrameHeight() * 0.8f));
		} else if (!value.empty()) {
			const float tw = CalcTextSize(value.c_str()).x;
			// SameLine(x) would add the table column's offset again and push the right column's values out of
			// the window; SetCursorPosX uses the same coordinates as GetCursorPosX
			SameLine();
			SetCursorPosX(std::max(x0 + w - tw - 10.0f, x0 + CalcTextSize(text.c_str()).x + 12.0f));
			TextUnformatted(value.c_str());
		}
		if (dis) EndDisabled();
		PopID();
		if (dis) return;
		if (hovered && g_hl != i) {
			g_hl = i;
			Act(std::format("hl|{}", i));
		}
		if (hovered && o.type == kKeymap && (o.flags & kUnmap) && !g_dlg.kind && g_unmapReq.exchange(false)) Act(std::format("unmap|{}", i));
		if (right && o.type > kHeader) Act(std::format("def|{}", i));
		if (!clicked) return;
		switch (o.type) {
		case kText: case kToggle: Act(std::format("sel|{}", i)); break;
		case kSlider: Act(std::format("slider|{}", i)); break;
		case kMenu: Act(std::format("menu|{}", i)); break;
		case kColor: Act(std::format("color|{}", i)); break;
		case kInput: Act(std::format("input|{}", i)); break;
		case kKeymap:
			g_dlg = {};
			g_dlg.kind = Dialog::kKey;
			g_dlg.idx = i;
			g_dlg.msg = text;
			g_dlg.sel = (o.flags & kUnmap) ? 1 : 0;
			g_keyGot = -2;
			g_keyWait = 1;
			Act(std::format("key|{}", i));
			break;
		default: break;
		}
	}

	void DrawDialog()
	{
		if (g_dlg.kind == Dialog::kNone) return;
		if (!g_dlg.shown) {
			OpenPopup("##mcmrdlg");
			g_dlg.shown = true;
		}
		SetNextWindowSize(ImVec2(520, 0));
		if (!BeginPopupModal("##mcmrdlg", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) return;
		auto done = [](const std::string& a) {
			if (!a.empty()) Act(a);
			g_dlg = {};
			CloseCurrentPopup();
		};
		const int  i = g_dlg.idx;
		const auto title = i >= 0 && i < static_cast<int>(g_opts.size()) ? Tr(g_opts[i].text) : std::string();
		if (!title.empty()) SeparatorText(title.c_str());
		switch (g_dlg.kind) {
		case Dialog::kSlider:
			{
				SetNextItemWidth(-1);
				const auto f = std::format("%.{}f", Decimals(Tr(g_dlg.fmt)));
				if (SliderFloat("##v", &g_dlg.val, g_dlg.min, g_dlg.max, f.c_str()))
					g_dlg.val = std::clamp(std::round((g_dlg.val - g_dlg.min) / g_dlg.step) * g_dlg.step + g_dlg.min, g_dlg.min, g_dlg.max);
				TextDisabled("%s", Fmt(g_dlg.fmt, g_dlg.val).c_str());
				if (Button(TF("Default ({0})", Fmt(g_dlg.fmt, g_dlg.def)).c_str())) g_dlg.val = g_dlg.def;
				SameLine();
				if (Button(T("Cancel"))) done("cancel");
				SameLine();
				if (Button(T("OK"))) done(std::format("sliderok|{}|{}", i, g_dlg.val));
				break;
			}
		case Dialog::kMenu:
			for (int k = 0; k < static_cast<int>(g_dlg.list.size()); ++k) {
				PushID(k);
				auto label = g_dlg.list[k] + (k == g_dlg.defSel ? "  (default)" : "");
				if (Selectable(label.c_str(), k == g_dlg.sel)) {
					PopID();
					done(std::format("menuok|{}|{}", i, k));
					break;
				}
				PopID();
			}
			if (g_dlg.kind != Dialog::kNone && Button(T("Cancel"))) done("cancel");
			break;
		case Dialog::kInput:
			SetNextItemWidth(-1);
			if (IsWindowAppearing()) SetKeyboardFocusHere();
			if (InputText("##t", g_dlg.buf, sizeof(g_dlg.buf), ImGuiInputTextFlags_EnterReturnsTrue)) {
				done(std::format("inputok|{}|{}", i, g_dlg.buf));
				break;
			}
			if (Button(T("Cancel"))) done("cancel");
			SameLine();
			if (Button(T("OK"))) done(std::format("inputok|{}|{}", i, g_dlg.buf));
			break;
		case Dialog::kColor:
			ColorPicker3("##c", g_dlg.col, ImGuiColorEditFlags_NoAlpha);
			if (Button(T("Cancel"))) done("cancel");
			SameLine();
			if (Button(T("OK"))) {
				auto ch = [](float v) { return std::clamp(static_cast<int>(std::lround(v * 255.0f)), 0, 255); };
				done(std::format("colorok|{}|{}", i, (ch(g_dlg.col[0]) << 16) | (ch(g_dlg.col[1]) << 8) | ch(g_dlg.col[2])));
			}
			break;
		case Dialog::kKey:
			{
				TextUnformatted(T("Press a new key ..."));
				TextDisabled("%s", T("Esc or the controller's Back button cancels."));
				const int got = g_keyGot.exchange(-2);
				if (got >= 0) {
					done(std::format("keyset|{}", got));
					break;
				}
				if (got == -1) {
					done("keycancel");
					break;
				}
				if (g_dlg.sel && Button(T("Unbind"))) {
					g_keyWait = 0;
					Act("keycancel");
					done(std::format("unmap|{}", i));
					break;
				}
				if (g_dlg.sel) SameLine();
				if (Button(T("Cancel"))) {
					g_keyWait = 0;
					done("keycancel");
					break;
				}
				break;
			}
		case Dialog::kMsg:
			TextWrapped("%s", g_dlg.msg.c_str());
			if (!g_dlg.cancel.empty()) {
				if (Button(g_dlg.cancel.c_str())) {
					done("msg|0");
					break;
				}
				SameLine();
			}
			if (Button(g_dlg.ok.empty() ? T("OK") : g_dlg.ok.c_str())) done("msg|1");
			break;
		case Dialog::kConfirm:
			TextWrapped("%s", g_dlg.msg.c_str());
			if (Button(T("Cancel"))) {
				done("");
				break;
			}
			SameLine();
			if (Button(g_dlg.ok.c_str())) done(g_dlg.action);
			break;
		case Dialog::kRename:
			TextUnformatted(T("Own name for this mod in the list (empty = its own name):"));
			SetNextItemWidth(-1);
			if (IsWindowAppearing()) SetKeyboardFocusHere();
			if (InputText("##n", g_dlg.buf, sizeof(g_dlg.buf), ImGuiInputTextFlags_EnterReturnsTrue)) {
				done(std::string("rename|") + g_dlg.buf);
				break;
			}
			if (Button(T("Cancel"))) {
				done("");
				break;
			}
			SameLine();
			if (Button(T("OK"))) done(std::string("rename|") + g_dlg.buf);
			break;
		case Dialog::kOffer:
			TextWrapped("%s", g_dlg.msg.c_str());
			if (Button(T("Never ask"))) {
				done("startoffer|2");
				break;
			}
			SameLine();
			if (Button(T("Not now"))) {
				done("startoffer|0");
				break;
			}
			SameLine();
			if (Button(T("Start all"))) done("startoffer|1");
			break;
		default: break;
		}
		EndPopup();
	}

	void DrawMods()
	{
		SetNextItemWidth(-1);
		InputTextWithHint("##search", T("Search mods ..."), g_search, sizeof(g_search));
		std::string q = g_search;
		std::transform(q.begin(), q.end(), q.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		if (Selectable(T("Profiles & Saving"), g_cur == kProf) && g_cur != kProf) {
			g_cur = kProf;
			g_dlg = {};
			g_info.clear();
			Act("proflist");
		}
		Separator();
		std::vector<const Mod*> list;
		int nHidden = 0;
		for (auto& m : g_mods) {
			if (m.hidden) ++nHidden;
			if (m.hidden && !g_showHidden && m.id != g_cur) continue;
			if (!q.empty()) {
				auto n = m.shown;
				std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				if (n.find(q) == std::string::npos) continue;
			}
			list.push_back(&m);
		}
		std::stable_sort(list.begin(), list.end(), [](const Mod* a, const Mod* b) {
			if ((a->pin >= 0) != (b->pin >= 0)) return a->pin >= 0;
			if (a->pin >= 0) return a->pin < b->pin;
			return _stricmp(a->shown.c_str(), b->shown.c_str()) < 0;
		});
		BeginChild("##modlist", ImVec2(0, 0));
		for (auto m : list) {
			PushID(m->id);
			auto label = (m->pin >= 0 ? "^ " : "") + m->shown + (m->saved > 0 ? "  (saved)" : "");
			if (m->hidden) label += "  (hidden)";
			if (Selectable(label.c_str(), m->id == g_cur) && m->id != g_cur) SelectMod(m->id, true);
			PopID();
		}
		if (nHidden && Selectable(g_showHidden ? T("Hide hidden mods") : TF("Show {0} hidden", nHidden).c_str())) g_showHidden = !g_showHidden;
		EndChild();
	}

	void DrawProfiles()
	{
		auto confirm = [](std::string msg, const char* ok, std::string action) {
			g_dlg = {};
			g_dlg.kind = Dialog::kConfirm;
			g_dlg.msg = std::move(msg);
			g_dlg.ok = ok;
			g_dlg.action = std::move(action);
		};
		BeginChild("##prof", ImVec2(0, 0));
		SeparatorText(T("Automatic"));
		TextWrapped(T("Every setting you change here is saved right away and restored automatically after loading a save or in a new game. "
					"Saved: %d settings in %d mods. To leave out a single mod, untick \"Restore on load\" at the top of its page."), g_prof.n, g_prof.mods);
		if (Button(T("Restore now"))) Act("restorenow");
		SeparatorText(T("Start profile for new games"));
		TextWrapped(T("Loaded automatically in the background in a new game once character creation is done. The automatically saved settings are "
					"applied on top. Current: %s."), g_prof.start.empty() ? T("none") : ("\"" + g_prof.start + "\"").c_str());
		if (!g_prof.start.empty() && Button(T("No start profile"))) Act("profstart|");
		if (!g_prof.gone.empty()) {
			SeparatorText(T("Removed mods"));
			TextWrapped(T("These mods are no longer installed, but settings of them are still saved, so loading a save reports them as not found. "
						"Forget removes their saved settings%s. If you install the mod again later, set it up again."),
				g_prof.start.empty() ? "" : (std::string(" ") + T("(and their part of the start profile)")).c_str());
			for (size_t k = 0; k < g_prof.gone.size(); ++k) {
				const auto n = Tr(g_prof.gone[k].first);
				PushID(1000 + static_cast<int>(k));
				TextUnformatted(n.c_str());
				SameLine();
				if (SmallButton(T("Forget"))) confirm(TF("Forget the saved settings of \"{0}\"?\nThis cannot be undone.", n), T("Forget"), std::format("forgetgone|{}", k));
				PopID();
			}
		}
		SeparatorText(T("Start buttons"));
		TextWrapped("%s", T("Some mods only run after you press their start button once (e.g. Bathing in Skyrim). In a new game the menu looks for such buttons "
					"once character creation is done. Off: do nothing. Ask: show the list and ask once. Auto: press them right away."));
		static const std::pair<char, const char*> modes[] = { { 'o', "Off" }, { 'q', "Ask" }, { 'a', "Auto" } };
		for (auto& [c, label] : modes) {
			if (RadioButton(T(label), g_prof.smode == c)) Act(std::format("startmode|{}", c));
			SameLine();
		}
		if (Button(T("Find start buttons now"))) Act("startscan");
		SeparatorText(T("Save profile"));
		TextWrapped("%s", T("Saves every setting of every mod into a profile. This takes a few minutes; you can close the menu and keep playing meanwhile."));
		if (!g_prof.name[0]) {
			const auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
			std::tm    tm{};
			localtime_s(&tm, &t);
			std::strftime(g_prof.name, sizeof(g_prof.name), "Profile %Y-%m-%d %H-%M", &tm);
		}
		SetNextItemWidth(GetContentRegionAvail().x * 0.6f);
		InputText("##pname", g_prof.name, sizeof(g_prof.name));
		SameLine();
		if (Button(T("Save all to profile"))) Act(std::string("profsave|") + g_prof.name);
		SeparatorText(T("Load profile"));
		if (g_prof.list.empty()) TextDisabled("%s", T("No profiles yet."));
		for (size_t k = 0; k < g_prof.list.size(); ++k) {
			const auto& n = g_prof.list[k];
			PushID(static_cast<int>(k));
			TextUnformatted((n + (n == g_prof.start ? std::string("  ") + T("(start profile)") : std::string())).c_str());
			SameLine();
			if (SmallButton(T("Load")))
				confirm(TF("Load profile \"{0}\"?\nAll mods are set to the values from the profile. Menus that no longer exist are listed afterwards.", n), T("Load"), "profload|" + n);
			if (n != g_prof.start) {
				SameLine();
				if (SmallButton(T("Use as start profile"))) Act("profstart|" + n);
			}
			SameLine();
			if (SmallButton(T("Delete"))) confirm(TF("Delete profile \"{0}\"?", n), T("Delete"), "profdel|" + n);
			PopID();
		}
		EndChild();
	}

	void DrawPage()
	{
		if (g_cur == kProf) {
			DrawProfiles();
			return;
		}
		auto m = FindMod(g_cur);
		if (!m) {
			TextDisabled("%s", T("Pick a mod on the left."));
			return;
		}
		TextUnformatted((g_title.empty() || g_title == Tr(m->name) ? m->shown : g_title).c_str());
		TextDisabled("%s", m->saved > 0 ? (m->saved == 1 ? TF("{0} setting saved", m->saved) : TF("{0} settings saved", m->saved)).c_str() : T("Nothing saved yet"));
		SameLine();
		bool restore = !m->excl;
		if (Checkbox(T("Restore on load"), &restore)) Act(std::format("excl|{}", restore ? 0 : 1));
		SameLine();
		if (SmallButton(T("Forget saved"))) Act("forget");
		SameLine();
		if (SmallButton(m->pin >= 0 ? T("Unpin") : T("Pin to top"))) Act(std::format("pin|{}", m->pin >= 0 ? 0 : 1));
		int nPinned = 0;
		for (auto& x : g_mods) nPinned += x.pin >= 0;
		if (m->pin > 0) {
			SameLine();
			if (SmallButton(T("Up"))) Act("pinmove|-1");
		}
		if (m->pin >= 0 && m->pin < nPinned - 1) {
			SameLine();
			if (SmallButton(T("Down"))) Act("pinmove|1");
		}
		SameLine();
		if (SmallButton(T("Rename"))) {
			g_dlg = {};
			g_dlg.kind = Dialog::kRename;
			strncpy_s(g_dlg.buf, m->alias.c_str(), _TRUNCATE);
		}
		SameLine();
		if (SmallButton(m->hidden ? T("Show in list again") : T("Hide from list"))) Act(std::format("hide|{}", m->hidden ? 0 : 1));
		if (m->btn > 0) {
			SameLine();
			const auto bm = m->bmode == 's' ? TF("Buttons ({0}): start myself", m->btn) : m->bmode == 'n' ? TF("Buttons ({0}): never press", m->btn) : TF("Buttons ({0}): press automatically", m->btn);
			if (SmallButton(bm.c_str())) Act(std::format("bmode|{}", m->bmode == 'a' ? 's' : m->bmode == 's' ? 'n' : 'a'));
		}
		if (!g_pages.empty()) {
			float x = 0;
			const float avail = GetContentRegionAvail().x;
			for (int k = 0; k < static_cast<int>(g_pages.size()); ++k) {
				const float bw = CalcTextSize(g_pages[k].c_str()).x + 20.0f;
				if (k && x + bw < avail) SameLine();
				else x = 0;
				x += bw + 8.0f;
				PushID(k);
				if (k == g_pageIdx) PushStyleColor(ImGuiCol_Button, *GetStyleColorVec4(ImGuiCol_ButtonActive));
				if (Button(g_pages[k].empty() ? " " : g_pages[k].c_str()) && k != g_pageIdx) {
					g_busy = true;
					g_dlg = {};
					Act(std::format("page|{}", k));
				}
				if (k == g_pageIdx) PopStyleColor();
				PopID();
			}
		}
		Separator();
		const float infoH = GetTextLineHeightWithSpacing() * 3.0f;
		BeginChild("##opts", ImVec2(0, -infoH));
		if (!g_hasPage || g_busy)
			TextDisabled("%s", T("Loading ..."));
		else if (g_opts.empty())
			TextDisabled("%s", g_pageIdx < 0 && !g_pages.empty() ? T("Pick a page above.") : T("No options on this page."));
		else if (BeginTable("##grid", 2, ImGuiTableFlags_SizingStretchSame)) {
			// SkyUI layout: option i is in row i / 2, column i % 2
			for (int r = 0; r * 2 < static_cast<int>(g_opts.size()); ++r) {
				TableNextRow();
				for (int c = 0; c < 2; ++c) {
					TableNextColumn();
					OptRow(r * 2 + c);
				}
			}
			EndTable();
		}
		EndChild();
		Separator();
		TextWrapped("%s", g_info.c_str());
	}

	void __stdcall Render()
	{
		if (!g_api.ok()) {
			TextWrapped("%s", T("This page needs MCM Replacer 1.0.5 or newer. MCM Replacer was not found, or it is too old."));
			return;
		}
		if (!g_opened) {
			Reset();
			g_opened = true;
			g_api.open(OnMessage);
		}
		Drain();
		if (!g_status.empty()) TextDisabled("%s", g_status.c_str());
		if (BeginTable("##layout", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
			TableSetupColumn("mods", ImGuiTableColumnFlags_WidthFixed, 300.0f);
			TableSetupColumn("page", ImGuiTableColumnFlags_WidthStretch);
			TableNextRow();
			TableNextColumn();
			DrawMods();
			TableNextColumn();
			DrawPage();
			EndTable();
		}
		DrawDialog();
		g_unmapReq = false;  // only for the option under the cursor in this frame
	}

	void __stdcall OnMenuEvent(SKSEMenuFramework::Model::EventType t)
	{
		if (t != SKSEMenuFramework::Model::kCloseMenu || !g_opened) return;
		g_opened = false;
		g_keyWait = 0;
		if (g_api.ok()) g_api.close();
	}

	void OnSkseMessage(SKSE::MessagingInterface::Message* m)
	{
		if (m->type == SKSE::MessagingInterface::kPostLoad) {
			g_pg = Polyglot::Get();  // optional: texts in the language picked for MCM Replacer (F1 > Polyglot)
			logger::info("Polyglot: {}", g_pg ? "found" : "not installed (English)");
			return;
		}
		if (m->type != SKSE::MessagingInterface::kDataLoaded) return;
		FindApi();
		logger::info("MCM Replacer interface: {}", g_api.ok() ? std::format("version {}", g_api.version()) : std::string("not found (MCM Replacer missing or older than 1.0.5)"));
		if (!SKSEMenuFramework::IsInstalled()) {
			logger::warn("SKSE Menu Framework not installed");
			return;
		}
		SKSEMenuFramework::SetSection("MCM Replacer");
		SKSEMenuFramework::AddSectionItem(T("Mod settings"), Render);  // fixed until the next start
		SKSEMenuFramework::AddEvent(OnMenuEvent, 0.0f);
		g_input = SKSEMenuFramework::AddInputEvent(OnInput);
		logger::info("registered with SKSE Menu Framework");
	}

	void SetupLog()
	{
		auto path = SKSE::log::log_directory();
		if (!path) return;
		*path /= "MCMReplacerSMF.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log = std::make_shared<spdlog::logger>("MCMRSMF", sink);
		log->set_pattern("[%H:%M:%S.%e] [%l] %v");
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);
		spdlog::set_default_logger(log);
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* skse)
{
	SKSE::Init(skse);
	SetupLog();
	logger::info("MCM Replacer - SKSE Menu Framework Bridge {}", SKSE::PluginDeclaration::GetSingleton()->GetVersion().string("."));
	SKSE::GetMessagingInterface()->RegisterListener(OnSkseMessage);
	return true;
}
