// MCM Replacer core. Finds every live SKI_ConfigBase script object in the Papyrus VM (no registration, no 128 limit)
// and runs the same script functions SkyUI's config manager would run. Results are read straight from the script's own
// buffers (_optionFlagsBuf, _textBuf, ...) when the call has finished; changes made later through UI.* (option values,
// flags, info text, message boxes) arrive via the watcher in hook.cpp.
#include "mcm.h"
#include "store.h"
#include "view.h"
#include "hook.h"
#include "PolyglotAPI.h"
#include <sstream>

namespace MCME::MCM
{
	void StartProfileRetry(Store::Set set);
	void StartAutoRetry(Store::Set set);
	void OfferStarts(Store::Set set, bool manual);
	void ScheduleScan(int seconds);

	namespace
	{
		using namespace RE::BSScript;
		using RE::BSTSmartPointer;
		using ObjPtr = BSTSmartPointer<Object>;
		using Clock = std::chrono::steady_clock;

		enum OptType { kEmpty = 0, kHeader, kText, kToggle, kSlider, kMenu, kColor, kKeymap, kInput };

		struct Config
		{
			ObjPtr      obj;
			std::string name;
			std::string script;
			bool        helper = false;  // MCM Helper (JSON) config
			std::string mo2;             // Mod Organizer 2 folder of the mod's plugin (only with ModNames = mo2)
		};

		// Data\SKSE\Plugins\MCMReplacer.ini "ModNames = mo2": show the Mod Organizer 2 folder name of each mod (own names
		// from Rename still win). Under MO2 a file opened through Data resolves to ...\mods\<folder>\<file>.
		bool UseMo2Names()
		{
			static const bool on = [] {
				std::ifstream f("Data/SKSE/Plugins/MCMReplacer.ini");
				std::string   l;
				bool          r = false;
				while (std::getline(f, l)) {
					std::string k;
					for (char ch : l)
						if (!std::isspace(static_cast<unsigned char>(ch))) k += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
					if (k.rfind("modnames=", 0) == 0) r = k.substr(9) == "mo2";
				}
				logger::info("mod names: {}", r ? "Mod Organizer 2 folders" : "MCM names");
				return r;
			}();
			return on;
		}

		std::string Mo2Folder(const std::string& plugin)
		{
			static std::map<std::string, std::string> cache;
			if (plugin.empty()) return {};
			if (auto it = cache.find(plugin); it != cache.end()) return it->second;
			std::string folder;
			const auto  wpath = SKSE::stl::utf8_to_utf16("Data\\" + plugin).value_or(std::wstring());
			HANDLE      h = CreateFileW(wpath.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
			if (h != INVALID_HANDLE_VALUE) {
				wchar_t buf[2048];
				const auto n = GetFinalPathNameByHandleW(h, buf, 2048, FILE_NAME_NORMALIZED);
				CloseHandle(h);
				if (n > 0 && n < 2048) {
					std::wstring p(buf, n), lp = p;
					for (auto& ch : lp) ch = static_cast<wchar_t>(towlower(ch));
					if (auto m = lp.rfind(L"\\mods\\"); m != std::wstring::npos) {
						const auto a = m + 6, b = p.find(L'\\', a);
						if (b != std::wstring::npos) folder = SKSE::stl::utf16_to_utf8(p.substr(a, b - a)).value_or(std::string());
					}
				}
			}
			logger::info("  MO2 folder of {}: {}", plugin, folder.empty() ? "(none)" : folder);
			return cache[plugin] = folder;
		}

		struct Option
		{
			int         type = 0;
			int         flags = 0;
			std::string text;
			std::string str;
			float       num = 0.0f;
		};

		struct Job
		{
			std::string                         fn;
			std::function<IFunctionArguments*()> args;
			std::function<void()>               after;  // VM thread, lock held; skipped when the mod changed meanwhile
			ObjPtr                              obj;    // script object the call goes to
			bool                                always = false;  // run 'after' even for another mod
			bool                                watch = false;   // background run: answer message boxes, give up when stuck
		};

		std::recursive_mutex     g_lock;
		struct Gone
		{
			std::string script, name;
			bool        start = false;  // also in the start profile
		};
		std::vector<Gone> g_gone;  // removed mods with saved settings, as last sent to the profiles page
		std::atomic_bool         g_active{ false };
		std::atomic_bool         g_bgRun{ false };   // a restore/profile run is going (also with the menu never opened)
		std::vector<Config>      g_configs;
		int                      g_cur = -1;
		std::string              g_page;
		int                      g_pageIdx = -1;
		std::vector<std::string> g_pages;
		std::vector<Option>      g_opts;
		int                      g_cursor = -1;
		std::string              g_info;
		std::string              g_title;
		std::vector<std::string> g_menuOptions;
		bool                     g_forceReset = false;
		int                      g_resetCount = 0;
		bool                     g_menuWatch = false;  // log every UI call while a menu list is requested  // page resets the mods asked for (a menu click may switch a mode instead)
		bool                     g_dirty = false;
		bool                     g_resetCursor = true;
		int                      g_keyIdx = -1;
		std::deque<Job>          g_jobs;
		bool                     g_running = false;
		Clock::time_point        g_jobStart;
		std::string              g_lastMod;  // reopened on the next Open()
		std::uint64_t            g_jobGen = 0;     // id of the running job
		ObjPtr                   g_runningObj;     // script object of the running job
		int                      g_recIdx = -1;    // option the user just changed (saved when the page is redrawn)
		int                      g_recMenu = -1;   // its menu index
		std::atomic_bool         g_autoArmed{ false };
		bool                     g_sawValue = false;  // the running job reported a new option value through UI.*
		std::string              g_runningFn;         // name of the running job's function
		std::string              g_runNote;           // result of the last background run, shown on the next Open
		std::atomic_bool         g_btnEffect{ false };    // the button the user just pressed changed something
		std::atomic_bool         g_btnCanceled{ false };  // ... or its question was answered with Cancel
		std::atomic_bool         g_newGame{ false };      // the game being loaded is a new game
		std::atomic_bool         g_startPending{ false }; // new game: restore / start profile wait for the character creation to close
		std::atomic<std::uint64_t> g_loadGen{ 0 };        // counts game loads (timers of an older load do nothing)
		std::set<std::string>    g_touched;               // mods changed in this game (by a run or the user): not fresh any more
		void Touch(const std::string& script, const std::string& name) { g_touched.insert(Store::Key(script, name)); }
		std::atomic_bool         g_scanWanted{ false };   // new game: look for start buttons once the restores are done
		std::atomic_bool         g_scanPending{ false };  // that look waits for the character creation to close
		Store::Set               g_offer;                 // start buttons found, waiting for the user's answer
		std::atomic_bool         g_msgOpen{ false };      // a mod's question is shown to the user: its call waits for the answer
		std::atomic<std::int64_t> g_msgAnswered{ 0 };     // when it was answered (steady clock, ms): the call finishes after it
		std::uint64_t            g_menuWaitGen = 0;
		std::uint64_t            g_btnPressGen = 0;       // background press of a remembered start button: may take up to 2 min
		Clock::time_point        g_btnPressStart;
		bool                     g_btnPressNext = false;  // the next background SelectOption is such a press       // click whose mod waits for the menu to close (view hidden meanwhile)
		Clock::time_point        g_menuWaitStart;

		// ---------- helpers ----------
		// Papyrus strings are bytes: most are UTF-8, but a script compiled from an ANSI file carries Windows-1252
		// ("C\xE9lestine"). One such byte made the whole script sent to the view invalid UTF-8: Magelight dropped it
		// (empty mod list) and Prisma read all of it as Latin-1 ("CÃ©lestine" for the correct names, 26.12. French
		// player). Valid UTF-8 stays as it is; every byte that is not part of a valid sequence is read as Windows-1252.
		std::string ToUtf8(std::string_view s)
		{
			static constexpr char16_t k1252[32] = { 0x20AC, 0x81, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
				0x2039, 0x0152, 0x8D, 0x017D, 0x8F, 0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161,
				0x203A, 0x0153, 0x9D, 0x017E, 0x0178 };
			std::string o;
			o.reserve(s.size() + 8);
			for (size_t i = 0; i < s.size();) {
				const auto c = static_cast<unsigned char>(s[i]);
				if (c < 0x80) {
					o += static_cast<char>(c);
					++i;
					continue;
				}
				const size_t n = c >= 0xC2 && c <= 0xDF ? 2 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
				bool ok = n && i + n <= s.size();
				for (size_t k = 1; ok && k < n; ++k) ok = (static_cast<unsigned char>(s[i + k]) & 0xC0) == 0x80;
				if (ok && n == 3) {  // no overlong forms, no surrogates
					const auto c1 = static_cast<unsigned char>(s[i + 1]);
					ok = !(c == 0xE0 && c1 < 0xA0) && !(c == 0xED && c1 >= 0xA0);
				} else if (ok && n == 4) {
					const auto c1 = static_cast<unsigned char>(s[i + 1]);
					ok = !(c == 0xF0 && c1 < 0x90) && !(c == 0xF4 && c1 >= 0x90);
				}
				if (ok) {
					o.append(s.substr(i, n));
					i += n;
					continue;
				}
				const unsigned u = c < 0xA0 ? k1252[c - 0x80] : c;
				if (u < 0x800) {
					o += static_cast<char>(0xC0 | (u >> 6));
					o += static_cast<char>(0x80 | (u & 0x3F));
				} else {
					o += static_cast<char>(0xE0 | (u >> 12));
					o += static_cast<char>(0x80 | ((u >> 6) & 0x3F));
					o += static_cast<char>(0x80 | (u & 0x3F));
				}
				++i;
			}
			return o;
		}

		std::string Esc(std::string_view raw)
		{
			const std::string s = ToUtf8(raw);
			std::string o;
			o.reserve(s.size() + 8);
			for (unsigned char ch : s) {
				switch (ch) {
				case '"': o += "\\\""; break;
				case '\\': o += "\\\\"; break;
				case '\n': o += "\\n"; break;
				case '\r': break;
				case '\t': o += "\\t"; break;
				default:
					if (ch < 0x20) o += std::format("\\u{:04x}", ch);
					else o += static_cast<char>(ch);
				}
			}
			return o;
		}
		std::string Q(std::string_view s) { return "\"" + Esc(s) + "\""; }

		// SkyUI translation keys: "$KEY" from interface\translations\<mod>_<language>.txt. Goes through the generic
		// GFxTranslator::Translate, because the installed translator is not necessarily the game's own class
		// (Scaleform Translation++ replaces it; reading the game's table directly crashed on 21.12.).
		bool SafeTranslate(RE::GFxTranslator* tr, RE::GFxTranslator::TranslateInfo* info)
		{
			__try {
				tr->Translate(info);
				return true;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}

		std::optional<std::string> Lookup(std::string_view key)
		{
			static RE::GFxTranslator* tr = [] {
				auto sm = RE::BSScaleformManager::GetSingleton();
				if (!sm || !sm->loader) return static_cast<RE::GFxTranslator*>(nullptr);
				return static_cast<RE::GFxTranslator*>(sm->loader->GetStateAddRef(RE::GFxState::StateType::kTranslator));
			}();
			static bool broken = false;
			if (!tr || broken) return std::nullopt;
			auto w = SKSE::stl::utf8_to_utf16(key);
			if (!w) return std::nullopt;
			RE::GFxWStringBuffer::Reserve<2048> res;
			RE::GFxWStringBuffer buf(res);
			RE::GFxTranslator::TranslateInfo info;
			info.key = w->c_str();
			info.result = &buf;
			if (!SafeTranslate(tr, &info)) {
				broken = true;
				logger::error("translator crashed - translations off");
				return std::nullopt;
			}
			if (!info.flags.all(RE::GFxTranslator::TranslateInfo::kTranslated) || buf.empty()) return std::nullopt;
			return SKSE::stl::utf16_to_utf8(std::wstring_view(buf.c_str(), buf.size()));
		}

		// SkyUI shows option texts as HTML, so mods write "<font color='#FF9900'>$KEY</font>" (Atlas Map Markers, 22.12.).
		// The view shows plain text: drop the tags, decode the common entities, then translate what is left.
		std::string PlainText(std::string_view s)
		{
			std::string o;
			bool        tag = false;
			for (char ch : s) {
				if (ch == '<') tag = true;
				else if (ch == '>') tag = false;
				else if (!tag) o += ch;
			}
			for (auto [e, c] : { std::pair{ "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&apos;", "'" }, { "&#39;", "'" }, { "&nbsp;", " " }, { "&amp;", "&" } })
				for (size_t p; (p = o.find(e)) != std::string::npos;) o.replace(p, std::strlen(e), c);
			return o;
		}

		std::string Tr(std::string_view s)
		{
			if (s.find('<') != std::string_view::npos && s.find('>') != std::string_view::npos) {
				auto plain = PlainText(s);
				if (plain.size() != s.size()) {
					const auto a = plain.find_first_not_of(" \t\r\n");
					if (a == std::string::npos) return {};
					const auto b = plain.find_last_not_of(" \t\r\n");
					const auto core = plain.substr(a, b - a + 1);
					if (core[0] == '$') return plain.substr(0, a) + Tr(core) + plain.substr(b + 1);
					return plain;
				}
			}
			if (s.empty() || s[0] != '$') return std::string(s);
			if (auto r = Lookup(s)) return *r;
			// "$KEY{arg}": translation of "$KEY{}" with the (translated) argument in place of "{}"
			const auto b = s.find('{');
			if (b != std::string_view::npos && s.back() == '}') {
				if (auto r = Lookup(std::string(s.substr(0, b)) + "{}")) {
					std::string out = *r;
					if (auto p = out.find("{}"); p != std::string::npos) out.replace(p, 2, Tr(s.substr(b + 1, s.size() - b - 2)));
					return out;
				}
			}
			return std::string(s);
		}
		// For the view: like Tr, but SkyUI's HTML stays (the view draws <font color>, <b>, <i>, <u>, <br> and drops the rest).
		// "$KEY" between tags is translated; a translation may bring its own tags too (MCM pages that colour their texts).
		std::string Display(std::string_view s)
		{
			if (s.find('<') == std::string_view::npos || s.find('>') == std::string_view::npos) return Tr(s);
			std::string out;
			size_t      i = 0;
			while (i < s.size()) {
				if (s[i] == '<') {
					const auto e = s.find('>', i);
					if (e == std::string_view::npos) {
						out += s.substr(i);
						break;
					}
					out += s.substr(i, e - i + 1);
					i = e + 1;
					continue;
				}
				auto e = s.find('<', i);
				if (e == std::string_view::npos) e = s.size();
				const auto seg = s.substr(i, e - i);
				const auto a = seg.find_first_not_of(" \t\r\n");
				if (a != std::string_view::npos && seg[a] == '$') {
					const auto b = seg.find_last_not_of(" \t\r\n");
					out += std::string(seg.substr(0, a)) + Tr(seg.substr(a, b - a + 1)) + std::string(seg.substr(b + 1));
				} else
					out += seg;
				i = e;
			}
			return out;
		}
		std::string QT(std::string_view s) { return Q(Display(s)); }

		std::string Num(float f)
		{
			if (!std::isfinite(f)) return "0";
			return std::format("{}", f);
		}

		const Variable* Var(Object* o, const char* name) { return o ? o->GetVariable(name) : nullptr; }

		std::vector<std::string> Strings(const Variable* v)
		{
			std::vector<std::string> out;
			if (!v || !v->IsArray()) return out;
			auto a = v->GetArray();
			if (!a) return out;
			for (std::uint32_t i = 0; i < a->size(); ++i) {
				auto& e = (*a)[i];
				out.emplace_back(e.IsString() ? std::string(e.GetString()) : std::string());
			}
			return out;
		}
		std::vector<float> Floats(const Variable* v)
		{
			std::vector<float> out;
			if (!v || !v->IsArray()) return out;
			auto a = v->GetArray();
			if (!a) return out;
			for (std::uint32_t i = 0; i < a->size(); ++i) out.push_back((*a)[i].GetFloat());
			return out;
		}
		std::vector<std::int32_t> Ints(const Variable* v)
		{
			std::vector<std::int32_t> out;
			if (!v || !v->IsArray()) return out;
			auto a = v->GetArray();
			if (!a) return out;
			for (std::uint32_t i = 0; i < a->size(); ++i) out.push_back((*a)[i].GetSInt());
			return out;
		}
		std::string String(const Variable* v) { return v && v->IsString() ? std::string(v->GetString()) : std::string(); }

		Object* Cur() { return g_cur >= 0 && g_cur < static_cast<int>(g_configs.size()) ? g_configs[g_cur].obj.get() : nullptr; }

		int Occurrence(const std::vector<Option>& opts, int idx)
		{
			int n = 0;
			for (int j = 0; j < idx; ++j)
				if (opts[j].type == opts[idx].type && opts[j].text == opts[idx].text) ++n;
			return n;
		}

		bool Storable(int type) { return type >= kToggle && type <= kInput; }

		// Progress lists, not settings (21.12.: LOTD Checklist, 2102 museum items on 24 pages, 15-19 s per page in its
		// own script = 7 of 9 minutes of a profile load). Never saved, loaded or restored. Known ones by script, others
		// are recognised while saving a profile: hundreds of toggles and nothing else.
		std::set<std::string> g_progressLists{ "dbm_dynamicmcmscript" };
		bool IsProgressList(const std::string& script)
		{
			std::string k = script;
			std::transform(k.begin(), k.end(), k.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
			return g_progressLists.contains(k);
		}

		// ---------- MCM Helper menus ----------
		// MCM Helper hands the entries of a menu/enum option straight to SkyUI's Journal Menu movie (Scaleform), not
		// through UI.InvokeStringA. With the Journal Menu closed they never arrive, so they are read from the mod's
		// Data\MCM\Config\<mod>\config.json instead: the page by its name, the option by its text and position.
		struct Json
		{
			enum Kind { kNull, kBool, kNum, kStr, kArr, kObj } kind = kNull;
			std::string                              s;
			std::vector<Json>                        a;
			std::vector<std::pair<std::string, Json>> o;
			const Json* Get(std::string_view k) const
			{
				for (auto& [n, v] : o)
					if (n == k) return &v;
				return nullptr;
			}
			std::string Str(std::string_view k) const
			{
				auto v = Get(k);
				return v && v->kind == kStr ? v->s : std::string();
			}
		};

		struct JsonParser
		{
			const std::string& t;
			size_t             i = 0;
			bool               bad = false;
			void Ws()
			{
				while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n')) ++i;
			}
			static void Utf8(std::string& out, unsigned c)
			{
				if (c < 0x80) out += static_cast<char>(c);
				else if (c < 0x800) { out += static_cast<char>(0xC0 | (c >> 6)); out += static_cast<char>(0x80 | (c & 0x3F)); }
				else if (c < 0x10000) { out += static_cast<char>(0xE0 | (c >> 12)); out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
				else { out += static_cast<char>(0xF0 | (c >> 18)); out += static_cast<char>(0x80 | ((c >> 12) & 0x3F)); out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
			}
			unsigned Hex4()
			{
				if (i + 4 > t.size()) { bad = true; return 0; }
				unsigned v = static_cast<unsigned>(std::strtoul(t.substr(i, 4).c_str(), nullptr, 16));
				i += 4;
				return v;
			}
			std::string Str()
			{
				std::string out;
				++i;  // opening quote
				while (i < t.size() && t[i] != '"') {
					char ch = t[i++];
					if (ch != '\\') { out += ch; continue; }
					if (i >= t.size()) break;
					ch = t[i++];
					switch (ch) {
					case 'n': out += '\n'; break;
					case 't': out += '\t'; break;
					case 'r': out += '\r'; break;
					case 'b': out += '\b'; break;
					case 'f': out += '\f'; break;
					case 'u': {
						unsigned c = Hex4();
						if (c >= 0xD800 && c < 0xDC00 && i + 6 <= t.size() && t[i] == '\\' && t[i + 1] == 'u') {
							i += 2;
							unsigned lo = Hex4();
							c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
						}
						Utf8(out, c);
						break;
					}
					default: out += ch;
					}
				}
				++i;  // closing quote
				return out;
			}
			Json Val(int depth = 0)
			{
				Json v;
				Ws();
				if (i >= t.size() || depth > 64) { bad = true; return v; }
				const char ch = t[i];
				if (ch == '{') {
					v.kind = Json::kObj;
					++i;
					for (Ws(); i < t.size() && t[i] != '}';) {
						if (t[i] != '"') { bad = true; return v; }
						auto k = Str();
						Ws();
						if (i < t.size() && t[i] == ':') ++i;
						v.o.emplace_back(std::move(k), Val(depth + 1));
						Ws();
						if (i < t.size() && t[i] == ',') { ++i; Ws(); }
						if (bad) return v;
					}
					++i;
				} else if (ch == '[') {
					v.kind = Json::kArr;
					++i;
					for (Ws(); i < t.size() && t[i] != ']';) {
						v.a.push_back(Val(depth + 1));
						Ws();
						if (i < t.size() && t[i] == ',') { ++i; Ws(); }
						if (bad) return v;
					}
					++i;
				} else if (ch == '"') {
					v.kind = Json::kStr;
					v.s = Str();
				} else {  // number, true, false, null: kept as text
					const size_t b = i;
					while (i < t.size() && t[i] != ',' && t[i] != '}' && t[i] != ']' && t[i] != ' ' && t[i] != '\r' && t[i] != '\n' && t[i] != '\t') ++i;
					v.s = t.substr(b, i - b);
					v.kind = v.s == "null" ? Json::kNull : (v.s == "true" || v.s == "false") ? Json::kBool : Json::kNum;
					if (b == i) bad = true;
				}
				return v;
			}
		};

		// config.json of the MCM Helper mod whose ModName (its "displayName") is this name; parsed once
		const Json* HelperConfig(const std::string& modName)
		{
			static std::map<std::string, std::shared_ptr<Json>> byName;
			static bool scanned = false;
			if (!scanned) {
				scanned = true;
				std::error_code ec;
				for (auto& d : std::filesystem::directory_iterator("Data/MCM/Config", ec)) {
					std::ifstream f(d.path() / "config.json", std::ios::binary);
					if (!f) continue;
					std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
					if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF) text.erase(0, 3);
					JsonParser p{ text };
					auto j = std::make_shared<Json>(p.Val());
					if (p.bad || j->kind != Json::kObj) continue;
					for (auto k : { "displayName", "modName" })
						if (auto n = j->Str(k); !n.empty() && !byName.contains(n)) byName[n] = j;
				}
				logger::info("MCM Helper: {} config.json names read", byName.size());
			}
			auto it = byName.find(modName);
			return it == byName.end() ? nullptr : it->second.get();
		}

		// entries a mod set from its script (MCM_ConfigBase.SetMenuOptions), per config object and control id; these win
		// over config.json, as in MCM Helper itself
		std::mutex                                                              g_helperLock;
		std::map<std::pair<const void*, std::string>, std::vector<std::string>> g_helperMenus;

		std::string Lower(std::string k);
		std::vector<std::string> HelperMenuEntries(const void* obj, const std::string& modName, const std::string& page, const std::vector<Option>& opts, int idx)
		{
			std::vector<std::string> out;
			if (idx < 0 || idx >= static_cast<int>(opts.size()) || opts[idx].type != kMenu) return out;
			auto cfg = HelperConfig(modName);
			if (!cfg) return out;
			const Json* content = nullptr;
			std::string fill = cfg->Str("cursorFillMode");
			if (auto pages = cfg->Get("pages"); pages && pages->kind == Json::kArr) {
				for (auto& p : pages->a)
					if (Lower(p.Str("pageDisplayName")) == Lower(page) || Lower(Tr(p.Str("pageDisplayName"))) == Lower(Tr(page))) {
						content = p.Get("content");
						if (auto f = p.Str("cursorFillMode"); !f.empty()) fill = f;
						break;
					}
			} else
				content = cfg->Get("content");
			if (!content || content->kind != Json::kArr) return out;
			// position of this option among the menu options with the same text, in the order they were added. Texts are
			// compared without case and translated: a runtime translator may change what the page shows ("Style" -> "style").
			auto norm = [](const std::string& s) { return Lower(Tr(s)); };
			const auto text = norm(opts[idx].text);
			bool       byText = false;
			for (auto& c : content->a) {
				const auto type = c.Str("type");
				if ((type == "menu" || type == "enum") && (norm(c.Str("text")) == text || Lower(c.Str("text")) == Lower(opts[idx].text))) byText = true;
			}
			// no control with that text: fall back to the position among all menu options of the page
			std::vector<int> same;
			for (int i = 0; i < static_cast<int>(opts.size()); ++i)
				if (opts[i].type == kMenu && (!byText || norm(opts[i].text) == text)) same.push_back(i);
			if (fill == "topToBottom")  // SkyUI numbers the grid row by row; this mode fills the left column first
				std::stable_sort(same.begin(), same.end(), [](int a, int b) { return std::pair(a % 2, a / 2) < std::pair(b % 2, b / 2); });
			const auto k = std::find(same.begin(), same.end(), idx) - same.begin();
			if (!byText) logger::info("  MCM Helper menu '{}': no control with that text in config.json, using menu #{} of the page", opts[idx].text, k);
			int n = 0;
			for (auto& c : content->a) {
				const auto type = c.Str("type");
				if (type != "menu" && type != "enum") continue;
				if (byText && norm(c.Str("text")) != text && Lower(c.Str("text")) != Lower(opts[idx].text)) continue;
				if (n++ != k) continue;
				if (const auto id = c.Str("id"); !id.empty() && obj) {
					std::scoped_lock l(g_helperLock);
					if (auto it = g_helperMenus.find({ obj, id }); it != g_helperMenus.end()) return it->second;
				}
				if (auto vo = c.Get("valueOptions"))
					if (auto list = vo->Get("options"); list && list->kind == Json::kArr)
						for (auto& e : list->a)
							if (e.kind == Json::kStr) out.push_back(e.s);
				break;
			}
			return out;
		}

		// ---------- JSON for the view ----------
		// own name from Rename, else (ModNames = mo2) the Mod Organizer 2 folder name, else none (the view shows the MCM name)
		std::string ShownAlias(const Config& c)
		{
			auto a = Store::Alias(c.script, c.name);
			return a.empty() ? c.mo2 : a;
		}

		std::string ModsJson()
		{
			std::string j = "[";
			for (size_t i = 0; i < g_configs.size(); ++i) {
				if (i) j += ',';
				auto& c = g_configs[i];
				j += std::format("{{\"id\":{},\"name\":{},\"script\":{},\"helper\":{},\"saved\":{},\"excl\":{},\"btn\":{},\"bmode\":\"{}\",\"hidden\":{},\"pin\":{},\"alias\":{}}}", i, QT(c.name), Q(c.script), c.helper ? "true" : "false",
					Store::SavedCount(c.script, c.name), Store::IsExcluded(c.script, c.name) ? "true" : "false",Store::ButtonCount(c.script, c.name), Store::ButtonMode(c.script, c.name), Store::IsHidden(c.script, c.name) ? "true" : "false", Store::PinIndex(c.script, c.name), Q(ShownAlias(c)));
			}
			return j + "]";
		}

		// pins and own names of all mods, after one of them changed: [[id, pin, alias], ...]
		void SendList()
		{
			std::string j = "[";
			for (size_t i = 0; i < g_configs.size(); ++i) {
				auto& c = g_configs[i];
				j += std::format("{}[{},{},{}]", i ? "," : "", i, Store::PinIndex(c.script, c.name), Q(ShownAlias(c)));
			}
			View::Js("mcm.list(" + j + "]);");
		}

		std::string PageJson()
		{
			int last = -1;
			for (int i = 0; i < static_cast<int>(g_opts.size()); ++i)
				if (g_opts[i].type != kEmpty) last = i;
			std::string opts = "[";
			for (int i = 0; i <= last; ++i) {
				auto& o = g_opts[i];
				if (i) opts += ',';
				opts += std::format("[{},{},{},{},{}]", o.type, o.flags, QT(o.text), o.type == kSlider ? Q(o.str) : QT(o.str), Num(o.num));
			}
			opts += "]";
			std::string pages = "[";
			for (size_t i = 0; i < g_pages.size(); ++i) {
				if (i) pages += ',';
				pages += QT(g_pages[i]);
			}
			pages += "]";
			return std::format("{{\"mod\":{},\"page\":{},\"pageIdx\":{},\"pages\":{},\"title\":{},\"opts\":{},\"resetCursor\":{}}}",
				g_cur, Q(g_page), g_pageIdx, pages, QT(g_title), opts, g_resetCursor ? "true" : "false");
		}

		void RecordLive()
		{
			const int idx = g_recIdx;
			const int menu = g_recMenu;
			g_recIdx = -1;
			g_recMenu = -1;
			if (!Cur() || idx < 0 || idx >= static_cast<int>(g_opts.size())) return;
			const auto& o = g_opts[idx];
			if (!Storable(o.type)) return;
			auto& c = g_configs[g_cur];
			Store::Entry e{ g_page, o.text, Occurrence(g_opts, idx), o.type, o.num, o.str, o.type == kMenu ? menu : -1 };
			Store::Record(c.script, c.name, e);
			Touch(c.script, c.name);
			View::Js(std::format("mcm.saved({},{});", g_cur, Store::SavedCount(c.script, c.name)));
		}

		void SendPage()
		{
			if (g_recIdx >= 0) RecordLive();
			View::Js("mcm.page(" + PageJson() + ");");
			g_resetCursor = false;
		}

		// ---------- buttons (text options) the user pressed ----------
		std::string Lower(std::string k)
		{
			std::transform(k.begin(), k.end(), k.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
			return k;
		}
		bool HasWord(const std::string& text, std::initializer_list<const char*> words)
		{
			const auto t = Lower(text) + " " + Lower(Tr(text));
			for (auto w : words)
				if (t.find(w) != std::string::npos) return true;
			return false;
		}
		// one-off or harmful when repeated after every load: never remembered
		bool OneOffButton(const std::string& text)
		{
			return HasWord(text, { "reset", "uninstall", "unstuck", "clear", "delete", "remove", "debug", "test", "save", "export", "dump", "print",
			                       "zurücksetzen", "zuruecksetzen", "deinstall", "löschen", "loeschen", "entfernen", "speichern", "fix", "repair", "rebuild", "refresh" });
		}
		// loads a preset/profile: values set before it are replaced by it
		bool PresetButton(const std::string& text) { return HasWord(text, { "preset", "profile", "load", "laden", "apply", "anwenden", "import" }); }

		// ---------- start buttons of mods not started yet ----------
		// 22.12. first try on Save5 (all mods running) found 12 false hits: feature toggles ("Enable nipple randomization"),
		// status lines ("Civil War Camps: Disabled"), "deactivate" containing "activate", the mod name inside the "$ATLAS_" key.
		// So: the shown text only, the start word first, and a page that shows hardly anything else.
		std::string Shown(const std::string& s)
		{
			std::string o, t = Tr(s);
			bool        tag = false;
			for (char ch : t) {
				if (ch == '<') tag = true;
				else if (ch == '>') tag = false;
				else if (!tag) o += ch;
			}
			o = Lower(o);
			while (!o.empty() && (o.back() == ' ' || o.back() == '.' || o.back() == '!' || o.back() == ':')) o.pop_back();
			while (!o.empty() && (o.front() == ' ' || o.front() == '[' || o.front() == '>')) o.erase(o.begin());
			return o;
		}
		bool BeginsWithStart(const std::string& shown)
		{
			for (auto w : { "start", "enable", "initiali", "activate", "install", "begin", "turn on", "launch", "set up", "setup", "starten", "aktivier", "einschalten" })
				if (shown.rfind(w, 0) == 0) return true;
			return shown == "mod enabled" || shown == "enabled";
		}
		// a status value that says the mod is not running ("Mod state: Disabled")
		bool OffValue(const std::string& v)
		{
			const auto s = Shown(v);
			if (s == "off" || s == "aus" || s == "no" || s == "none") return false;  // too common for any setting
			for (auto w : { "disabled", "inactive", "not running", "not started", "stopped", "not initiali", "uninitiali", "not active", "not enabled", "deaktiviert",
			                "inaktiv", "nicht gestartet" })
				if (s == w || s.rfind(std::string("mod ") + w, 0) == 0) return true;
			return false;
		}
		// the shown label names the mod itself ("Enable Magic Pocket")
		bool NamesMod(const std::string& label, const std::string& modName)
		{
			const auto  n = Shown(modName);
			std::string w;
			for (size_t i = 0; i <= n.size(); ++i) {
				const unsigned char ch = i < n.size() ? static_cast<unsigned char>(n[i]) : ' ';
				if (std::isalnum(ch) || ch >= 0x80) {
					w += static_cast<char>(ch);
					continue;
				}
				if (w.size() >= 4 && w != "skyrim" && w != "settings" && w != "menu" && w != "mods" && w != "options" && w != "config" &&
				    w != "special" && w != "edition" && w != "immersive" && w != "better" && w != "more" && label.find(w) != std::string::npos)
					return true;
				w.clear();
			}
			return false;
		}
		bool StartCandidate(const std::vector<Option>& opts, int idx, const std::string& modName)
		{
			const auto& o = opts[idx];
			if ((o.flags & 3) || (o.type != kText && o.type != kToggle)) return false;
			if (o.text.empty() || OneOffButton(o.text) || PresetButton(o.text)) return false;
			const auto label = Shown(o.text);
			int        n = 0;
			for (auto& x : opts)
				if (!(x.flags & 2) && ((x.type >= kToggle && x.type <= kInput) || (x.type == kText && !x.text.empty()))) n++;
			if (o.type == kText) {
				// "Mod State: Disabled" (Bathing in Skyrim)
				const bool stateLine = (label.find("mod") != std::string::npos && (label.find("stat") != std::string::npos || label.find("zustand") != std::string::npos));
				if (stateLine && !o.str.empty() && OffValue(o.str)) return true;
				// a start button on a page that waits for it; a sentence is a hint ("Enable Last Seed to view this page."), not a button
				const auto words = 1 + std::count(label.begin(), label.end(), ' ');
				return n <= 3 && words <= 4 && (BeginsWithStart(label) || (!o.str.empty() && BeginsWithStart(Shown(o.str))));
			}
			// the mod's own on switch, (nearly) alone on its page; "Enable Fortify Skill Caps" is a feature, not the mod
			return o.num == 0.0f && n <= 2 && BeginsWithStart(label) && NamesMod(label, modName);
		}

		// nearest header above an option (same column first: SkyUI fills left/right alternately)
		std::string HeaderOf(const std::vector<Option>& opts, int idx)
		{
			for (int step : { 2, 1 })
				for (int i = idx - step; i >= 0; i -= step)
					if (opts[i].type == kHeader) return opts[i].text;
			return {};
		}

		// some mods load presets with a checkbox (SmoothCam "Load Preset: Slot 3"): a toggle under a preset header or on a
		// preset page acts like a button and is remembered as one (menuIdx keeps the real type)
		bool PresetToggle(const std::vector<Option>& opts, int idx, const std::string& page)
		{
			const auto& o = opts[idx];
			if (o.type != kToggle) return false;
			const auto hdr = HeaderOf(opts, idx);
			if (OneOffButton(o.text) || OneOffButton(hdr)) return false;
			return PresetButton(o.text) || PresetButton(hdr) || (hdr.empty() && PresetButton(page));
		}

		void BtnState(int id)
		{
			if (id < 0 || id >= static_cast<int>(g_configs.size())) return;
			auto& c = g_configs[id];
			View::Js(std::format("mcm.btnState({},{},{},\"{}\");", id, Store::SavedCount(c.script, c.name), Store::ButtonCount(c.script, c.name), Store::ButtonMode(c.script, c.name)));
		}

		void OnButtonDone(const Store::Entry& e, int cur)
		{
			if (cur < 0 || cur >= static_cast<int>(g_configs.size())) return;
			auto& c = g_configs[cur];
			if (!g_btnEffect || g_btnCanceled) {
				logger::info("button '{}' of {}: {} - not remembered", e.text, c.name, g_btnCanceled ? "canceled" : "no effect");
				return;
			}
			if (OneOffButton(e.text)) {
				logger::info("button '{}' of {}: one-off action - not remembered", e.text, c.name);
				return;
			}
			const bool preset = PresetButton(e.text) || e.menuIdx == kToggle;
			Store::Record(c.script, c.name, e, preset);
			Touch(c.script, c.name);
			logger::info("button '{}' of {} remembered{}", e.text, c.name, preset ? " (preset: earlier values dropped)" : "");
			BtnState(cur);
		}

		// ---------- job queue: one script call at a time, like SkyUI ----------
		class Done final : public IStackCallbackFunctor
		{
		public:
			explicit Done(std::function<void()> f) : fn(std::move(f)) {}
			void operator()(Variable) override { fn(); }
			void SetObject(const ObjPtr&) override {}

		private:
			std::function<void()> fn;
		};

		void RunNext();
		void ReadPage();
		void ReadPages();
		void Watchdog(std::uint64_t gen, const std::string& fn);
		void UserWatchdog(std::uint64_t gen, const std::string& fn, ObjPtr obj);
		bool job_quiet(const std::string& fn) { return fn == "SetPage" || fn == "OpenConfig" || fn == "CloseConfig"; }
		Job Call(std::string fn, std::function<IFunctionArguments*()> args = {}, std::function<void()> after = {});

		void AfterJob()
		{
			if (g_forceReset && Cur()) {
				g_forceReset = false;
				g_resetCursor = false;
				const auto page = g_page;
				const auto idx = g_pageIdx;
				g_jobs.push_front(Call("SetPage", [page, idx] { return RE::MakeFunctionArguments(RE::BSFixedString(page), static_cast<std::int32_t>(idx)); }, [] { ReadPage(); }));
			}
			if (g_dirty && g_jobs.empty()) {
				g_dirty = false;
				SendPage();
			}
		}

		void Enqueue(Job j)
		{
			std::scoped_lock l(g_lock);
			g_jobs.push_back(std::move(j));
			RunNext();
		}

		void RunNext()
		{
			while (!g_running && !g_jobs.empty() && !g_jobs.front().obj) g_jobs.pop_front();
			if (g_running || g_jobs.empty()) return;
			auto job = std::move(g_jobs.front());
			g_jobs.pop_front();
			auto obj = job.obj;
			g_running = true;
			g_runningObj = obj;
			g_sawValue = false;
			g_runningFn = job.fn;
			g_jobStart = Clock::now();
			const auto gen = ++g_jobGen;
			auto fn = job.fn;
			auto after = job.after;
			const bool always = job.always;
			BSTSmartPointer<IStackCallbackFunctor> cb(new Done([fn, after, obj, always, gen] {
				std::scoped_lock l(g_lock);
				if (gen != g_jobGen || !g_running) {
					logger::warn("  {} finished late (given up before) - ignored", fn);
					return;
				}
				const auto ms = std::chrono::duration<double, std::milli>(Clock::now() - g_jobStart).count();
				if (ms > 50.0 || !job_quiet(fn)) logger::info("  {} done in {:.1f} ms", fn, ms);
				g_running = false;
				g_runningObj.reset();
					if (after && (always || obj.get() == Cur())) after();
					AfterJob();
					if (g_menuWaitGen == gen) {  // the mod finished its work outside the menu: show the menu again
						g_menuWaitGen = 0;
						logger::info("  {} finished after the menu was closed - menu back", fn);
						SKSE::GetTaskInterface()->AddTask([] {
							View::Show();
							std::scoped_lock l2(g_lock);
							g_dirty = true;
							if (Cur()) {  // the mod changed its state (BiS: Working... -> Enabled, new pages): read it fresh
								g_jobs.push_back(Call("CloseConfig", {}, {}));
								g_page.clear();
								g_pageIdx = -1;
								g_resetCursor = true;
								Enqueue(Call("OpenConfig", {}, [] { ReadPage(); ReadPages(); }));
							} else if (!g_running && g_jobs.empty())
								AfterJob();
						});
					}
					RunNext();
			}));
			if (job.watch) {
				if (fn == "SelectOption" && g_btnPressNext) {
					g_btnPressNext = false;
					g_btnPressGen = gen;
					g_btnPressStart = Clock::now();
				}
				Watchdog(gen, fn);
			}
			else UserWatchdog(gen, fn, obj);
			auto vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			if (!vm || !vm->DispatchMethodCall1(obj, RE::BSFixedString(fn), job.args ? job.args() : RE::MakeFunctionArguments(), cb)) {
				logger::error("could not call {}", fn);
				g_running = false;
				g_runningObj.reset();
				RunNext();
			}
		}

		Job Call(std::string fn, std::function<IFunctionArguments*()> args, std::function<void()> after)
		{
			return Job{ std::move(fn), std::move(args), std::move(after), Cur() ? g_configs[g_cur].obj : ObjPtr(), false };
		}

		IFunctionArguments* IntArg(int i) { return RE::MakeFunctionArguments(static_cast<std::int32_t>(i)); }

		// reads the option buffers after OpenConfig/SetPage
		std::vector<Option> ReadOpts(Object* o)
		{
			auto flags = Ints(Var(o, "_optionFlagsBuf"));
			auto texts = Strings(Var(o, "_textBuf"));
			auto strs = Strings(Var(o, "_strValueBuf"));
			auto nums = Floats(Var(o, "_numValueBuf"));
			std::vector<Option> out(128);
			for (size_t i = 0; i < 128 && i < flags.size(); ++i) {
				out[i].type = flags[i] % 256;
				out[i].flags = flags[i] / 256;
				if (i < texts.size()) out[i].text = texts[i];
				if (i < strs.size()) out[i].str = strs[i];
				if (i < nums.size()) out[i].num = nums[i];
			}
			return out;
		}

		void ReadPage()
		{
			g_opts = ReadOpts(Cur());
			g_dirty = true;
		}



		void ReadPages()
		{
			auto o = Cur();
			g_pages.clear();
			if (!o) return;
			if (auto p = o->GetProperty("Pages")) g_pages = Strings(p);
		}

		// ---------- scan ----------
		std::vector<Config> ScanConfigs()
		{
			std::vector<Config> found;
			auto vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			if (!vm) return found;
			{
				RE::BSSpinLockGuard guard(vm->attachedScriptsLock);
				for (auto& [handle, scripts] : vm->attachedScripts) {
					for (auto& s : scripts) {
						Object* o = s.get();
						if (!o) continue;
						auto type = o->GetTypeInfo();
						bool isConfig = false, helper = false;
						for (auto t = type; t; t = t->GetParent()) {
							const char* n = t->GetName();
							if (!n) continue;
							if (_stricmp(n, "SKI_ConfigBase") == 0) isConfig = true;
							if (_stricmp(n, "MCM_ConfigBase") == 0) helper = true;
						}
						if (!isConfig) continue;
						// an empty placeholder script (left in Data so old saves load after a mod was removed) has no code
						// of its own; MCM Helper configs may be empty too, they get their pages from config.json
						if (!helper && type && _stricmp(type->GetName(), "SKI_ConfigBase") != 0 && type->GetNumMemberFuncs() == 0 &&
							type->GetNumVariables() == 0 && type->GetNumGlobalFuncs() == 0)
							continue;
						auto init = o->GetVariable("_initialized");
						if (!init || !init->GetBool()) continue;  // quest not started / OnInit not run
						std::string name = String(o->GetProperty("ModName"));
						if (name.empty()) continue;
						std::string mo2;
						if (UseMo2Names()) {
							auto policy = vm->GetObjectHandlePolicy();
							auto form = policy ? static_cast<RE::TESForm*>(policy->GetObjectForHandle(static_cast<RE::VMTypeID>(RE::FormType::Quest), handle)) : nullptr;
							if (auto file = form ? form->GetFile(0) : nullptr) mo2 = Mo2Folder(file->fileName);
						}
						found.push_back({ ObjPtr(o), name, type && type->GetName() ? type->GetName() : "", helper, mo2 });
					}
				}
			}
			// sort by the name the list shows: translated ("$SUNHELM_NAME"), without colour tags, and without the leading
			// spaces and signs some mods put in front to be listed first in SkyUI
			std::vector<std::pair<std::string, size_t>> keys;
			for (size_t i = 0; i < found.size(); ++i) {
				std::string k = Tr(found[i].name);
				const auto a = std::find_if(k.begin(), k.end(), [](unsigned char ch) { return ch >= 0x80 || std::isalnum(ch); });
				k.erase(k.begin(), a);
				std::transform(k.begin(), k.end(), k.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
				keys.push_back({ std::move(k), i });
			}
			std::stable_sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
			std::vector<Config> sorted;
			sorted.reserve(found.size());
			for (auto& [k, i] : keys) sorted.push_back(std::move(found[i]));
			return sorted;
		}

		void Scan()
		{
			g_configs = ScanConfigs();
			logger::info("found {} MCM configs", g_configs.size());
		}

		std::vector<std::string> Split(const std::string& s, size_t maxParts)
		{
			std::vector<std::string> out;
			size_t start = 0;
			while (out.size() + 1 < maxParts) {
				auto p = s.find('|', start);
				if (p == std::string::npos) break;
				out.push_back(s.substr(start, p - start));
				start = p + 1;
			}
			out.push_back(s.substr(start));
			return out;
		}

		void SelectMod(int id)
		{
			std::scoped_lock l(g_lock);
			if (id < 0 || id >= static_cast<int>(g_configs.size())) return;
			if (id == g_cur) return;
			// jobs not started yet are no longer wanted, but a queued CloseConfig of the last session must still run
			std::erase_if(g_jobs, [](const Job& j) { return !j.always && j.fn != "CloseConfig"; });
			if (Cur()) g_jobs.push_back(Call("CloseConfig", {}, {}));  // close the previous one first (as SkyUI does)
			g_recIdx = -1;
			g_cur = id;
			g_lastMod = g_configs[id].name;
			g_page.clear();
			g_pageIdx = -1;
			g_info.clear();
			g_title = g_configs[id].name;
			g_resetCursor = true;
			logger::info("open {} ({})", g_configs[id].name, g_configs[id].script);
			Enqueue(Call("OpenConfig", {}, [] { ReadPage(); ReadPages(); }));
		}
	}

	namespace
	{
		// after a change by the user: the new value normally arrives through UI.SetFloat/SetString. Some setups suppress
		// those calls (here: SKI_ConfigBase patched by MCM Recorder), so without them the page is read again before the
		// value is drawn and saved.
		void Dirty()
		{
			g_dirty = true;
			if (g_recIdx >= 0 && !g_sawValue) g_forceReset = true;
		}

		// ---------- background runs: automatic restore, profile load, profile save ----------
		enum class RunKind { kAuto, kProfileLoad, kDump, kStartScan };

		struct Run
		{
			RunKind                  kind = RunKind::kAuto;
			std::string              label;  // profile name
			bool                     manual = false;
			std::vector<Config>      configs;
			Store::Set               want;   // restore: wanted values per mod; dump: collected values
			size_t                   mi = 0;
			ObjPtr                   obj;
			std::vector<std::string> modPages;  // "Pages" property of the open mod
			std::vector<std::string> pages;     // pages to visit
			size_t                   pi = 0;
			std::deque<size_t>       pending;   // restore: entries of this page still to check
			std::deque<size_t>       retry;     // restore: not found yet - a change on this page may still show it
			bool                     pageChanged = false, retried = false;
			std::deque<int>          menus;     // dump: menu options whose index is still unknown
			std::deque<size_t>       buttons;   // restore: buttons of this mod still to press (before any value)
			bool                     skipValues = false;
			char                     bmode = 'a';
			std::vector<std::string> selfStart; // mods the user starts himself (button not pressed)
			int                      pressed = 0;
			bool                     pressedHere = false;  // a start button of the current mod was pressed
			bool                     startProfile = false, retryPass = false;
			bool                     startPress = false;  // pressing start buttons found by a scan
			std::vector<std::string> started;             // mods started by that
			Store::Set               missingMods;
			std::set<size_t>         notFoundMods;  // mods with options not found (want index): a mod started by this run shows them later
			std::vector<std::string> missing;
			std::vector<std::string> hung;      // menus skipped because a call did not come back
			std::vector<std::string> scanned;   // start scan: keys of the menus looked at
			int                      knownNoStart = 0;
			int                      changed = 0, failed = 0, checked = 0, skippedFresh = 0;
			Clock::time_point        t0;
		};
		std::unique_ptr<Run> g_run;

		void NextMod();
		void NextPage();

		void Progress()
		{
			if (!g_run || !View::IsOpen()) return;
			const bool   all = g_run->kind == RunKind::kDump || g_run->kind == RunKind::kStartScan;
			const size_t total = all ? g_run->configs.size() : g_run->want.size();
			const char*  what = g_run->kind == RunKind::kDump      ? "Saving profile" :
			                    g_run->kind == RunKind::kStartScan ? "Looking for start buttons" :
			                    g_run->startPress                  ? "Pressing start buttons" :
			                    g_run->kind == RunKind::kProfileLoad ? "Loading profile" : "Restoring settings";
			View::Js(std::format("mcm.runInfo({},false);", Q(std::format("{}: {} of {} mods", what, std::min(g_run->mi + 1, total), total))));
		}

		Job RJ(std::string fn, std::function<IFunctionArguments*()> args, std::function<void()> after)
		{
			Job j{ std::move(fn), std::move(args), std::move(after), g_run ? g_run->obj : ObjPtr(), true, true };
			return j;
		}

		void Finish(const std::string& error = {})
		{
			if (!g_run) return;
			auto  r = std::move(g_run);
			g_bgRun = false;
			if (!r->retryPass && r->kind != RunKind::kDump)
				for (auto i : r->notFoundMods)  // this run changed the mod (e.g. switched it on): its other options come after its start
					if (i < r->want.size() && g_touched.contains(Store::Key(r->want[i].script, r->want[i].name))) {
						logger::info("{}: options appear after the mod's start - tried again later", r->want[i].name);
						r->missingMods.push_back(r->want[i]);
					}
			Store::SaveNewGameValues();
			const auto secs = std::chrono::duration<double>(Clock::now() - r->t0).count();
			std::string msg;
			if (r->kind == RunKind::kDump) {
				const bool ok = error.empty() && Store::Save(Store::ProfilePath(r->label), r->want);
				size_t     n = 0;
				for (auto& m : r->want) n += m.entries.size();
				msg = ok ? std::format("Profile \"{}\" saved: {} mods, {} settings ({:.0f} s).", r->label, r->want.size(), n, secs)
				         : std::format("Profile \"{}\" could not be saved. {}", r->label, error);
				SendProfiles();
			} else if (r->kind == RunKind::kStartScan) {
				logger::info("start scan finished: {} mods wait for a start ({:.0f} s) {}", r->want.size(), secs, error);
				if (!r->hung.empty()) logger::info("start scan: {} menus did not respond", r->hung.size());
				if (r->knownNoStart) logger::info("start scan: {} menus skipped (no start button in an earlier new game)", r->knownNoStart);
				if (error.empty() && r->hung.empty()) {
					std::vector<std::string> waiting;
					for (auto& m : r->want) waiting.push_back(Store::Key(m.script, m.name));
					std::erase_if(r->scanned, [&](const std::string& k) { return std::find(waiting.begin(), waiting.end(), k) != waiting.end(); });
					Store::SetNoStart(r->scanned, waiting);
				}
				OfferStarts(std::move(r->want), r->manual);
				return;
			} else if (r->startPress) {
				msg = std::format("Start buttons pressed: {} ({:.0f} s).", r->started.size(), secs);
				for (auto& m : r->started) msg += "\n  - " + m;
			} else {
				const char* what = r->kind == RunKind::kProfileLoad ? "Profile loaded" : "Settings restored";
				msg = std::format("{}: {} changed, {} checked ({:.0f} s).", r->startProfile ? "Start profile loaded" : what, r->changed, r->checked, secs);
				if (r->pressed) msg += std::format(" {} buttons pressed.", r->pressed);
				if (r->skippedFresh) logger::info("  {} menus not opened: their saved values are those of a new game", r->skippedFresh);
				if (r->failed) msg += std::format(" {} could not be applied (see log).", r->failed);
				if (!r->missing.empty()) {
					msg += "\nNot found:";
					for (auto& m : r->missing) msg += "\n  - " + m;
				}
				if (!r->selfStart.empty()) {
					msg += "\nStart these yourself (start button not pressed; afterwards use \"Restore now\" for the values):";
					for (auto& m : r->selfStart) msg += "\n  - " + m;
				}
				const bool autoRetry = r->kind == RunKind::kAuto && !r->manual && !r->retryPass && !r->missingMods.empty();
				if ((r->startProfile || autoRetry) && !r->retryPass && !r->missingMods.empty()) msg += "\nMissing menus are tried again in 60 s.";
				if (!error.empty()) msg += "\nAborted: " + error;
			}
			if (!r->hung.empty()) {
				msg += "\nSkipped (menu did not respond):";
				for (auto& m : r->hung) msg += "\n  - " + m;
			}
			logger::info("run finished: {}", msg);
			const bool problem = !r->missing.empty() || !error.empty() || r->failed || !r->hung.empty() || !r->selfStart.empty();
			const bool retryFollows = r->kind == RunKind::kAuto && !r->manual && !r->retryPass && !r->missingMods.empty() && error.empty();
			const bool quietAuto = r->kind == RunKind::kAuto && !r->manual && !r->startPress && r->changed == 0 && (!problem || retryFollows);
			g_runNote = quietAuto ? std::string() : msg;
			if (View::IsOpen()) View::Js(std::format("mcm.runInfo({},{});", Q(msg), problem ? "true" : "false"));
			if (!quietAuto) {
				std::string note = "MCM Replacer: " + msg.substr(0, msg.find('\n'));
				if (!r->missing.empty()) note += std::format(" {} menus not found.", r->missing.size());
				SKSE::GetTaskInterface()->AddTask([note] { Notify(note.c_str()); });
			}
			if (retryFollows) {
				// menus that register late (e.g. Bathing in Skyrim right after the character creation) get a second chance
				auto rest = std::make_shared<Store::Set>(std::move(r->missingMods));
				std::thread([rest] {
					std::this_thread::sleep_for(std::chrono::seconds(60));
					SKSE::GetTaskInterface()->AddTask([rest] { StartAutoRetry(std::move(*rest)); });
				}).detach();
			}
			if (r->startProfile) {
				// new game: menus that registered late get a second chance, then the automatic set goes on top
				const bool again = !r->retryPass && !r->missingMods.empty();
				auto       rest = std::make_shared<Store::Set>(std::move(r->missingMods));
				std::thread([again, rest] {
					std::this_thread::sleep_for(std::chrono::seconds(again ? 60 : 2));
					SKSE::GetTaskInterface()->AddTask([again, rest] {
						if (again) StartProfileRetry(std::move(*rest));
						else StartAutoRestore(false);
					});
				}).detach();
			} else if (!retryFollows && !r->startPress && r->kind != RunKind::kDump) {
				ScheduleScan(15);  // new game: the restores are done, now the mods that still wait for their start
			}
		}

		const Config* FindConfig(const std::vector<Config>& list, const std::string& script, const std::string& name)
		{
			for (auto& c : list)
				if (c.script == script && c.name == name) return &c;
			for (auto& c : list)
				if (c.name == name) return &c;  // script renamed in an update
			for (auto& c : list)
				if (c.script == script) return &c;  // ModName changed
			return nullptr;
		}

		void OnPage();
		void NextButton();

		// New game, mod untouched in this game: its pages look like in every fresh game (Store new-game values)
		bool Fresh(const Store::Mod& m) { return g_newGame && !g_touched.contains(Store::Key(m.script, m.name)); }
		// all saved values of this page (or of the whole mod: page == nullptr) are what a fresh new game has anyway
		bool AllNewGameValues(const Store::Mod& m, const std::string* page)
		{
			bool any = false;
			for (auto& e : m.entries) {
				if (page && e.page != *page) continue;
				if (e.type == kText) return false;  // a button: the mod has to be opened
				bool known = false;
				if (!Store::IsNewGameValue(m.script, m.name, e, known) || !known) return false;
				any = true;
			}
			return any;
		}

		void VisitPage()
		{
			auto&       r = *g_run;
			const auto  page = r.pages[r.pi];
			int         idx = -1;
			for (size_t i = 0; i < r.modPages.size(); ++i)
				if (r.modPages[i] == page) idx = static_cast<int>(i);
			Enqueue(RJ("SetPage", [page, idx] { return RE::MakeFunctionArguments(RE::BSFixedString(page), static_cast<std::int32_t>(idx)); }, [] { OnPage(); }));
		}

		void NextPage()
		{
			if (!g_run) return;
			auto& r = *g_run;
			if (r.pi >= r.pages.size()) {
				Enqueue(RJ("CloseConfig", {}, [] {
					if (!g_run) return;
					g_run->mi++;
					NextMod();
				}));
				return;
			}
			r.pending.clear();
			r.retry.clear();
			r.pageChanged = r.retried = false;
			if (r.kind != RunKind::kDump && r.kind != RunKind::kStartScan) {
				auto& m = r.want[r.mi];
				for (size_t i = 0; i < m.entries.size(); ++i)
					if (m.entries[i].page == r.pages[r.pi] && m.entries[i].type != kText) r.pending.push_back(i);
			}
			VisitPage();
		}

		void OnOpened()
		{
			if (!g_run) return;
			auto& r = *g_run;
			r.modPages.clear();
			if (auto p = r.obj->GetProperty("Pages")) r.modPages = Strings(p);
			r.pages.clear();
			r.pi = 0;
			if (r.kind == RunKind::kDump) {
				r.pages = r.modPages;
				if (r.pages.empty()) r.pages.push_back("");
				NextPage();
				return;
			}
			if (r.kind == RunKind::kStartScan) {
				// a start option sits on the first pages (or on the only page of a mod without pages)
				for (size_t i = 0; i < r.modPages.size() && i < 2; ++i) r.pages.push_back(r.modPages[i]);
				if (r.pages.empty()) r.pages.push_back("");
				NextPage();
				return;
			}
			auto& m = r.want[r.mi];
			r.buttons.clear();
			r.skipValues = false;
			r.pressedHere = false;
			r.bmode = Store::ButtonMode(m.script, m.name);
			for (size_t i = 0; i < m.entries.size(); ++i)
				if (m.entries[i].type == kText) r.buttons.push_back(i);
			NextButton();
		}

		void StartValues();

		// a pressed start button often finishes its work when the menu closes (Bathing in Skyrim: "Exit the MCM to
		// finalize initialization"): close, give it a few seconds, open again, then set the values
		void ReopenThenValues()
		{
			auto* rp = g_run.get();
			Enqueue(RJ("CloseConfig", {}, [rp] {
				std::thread([rp] {
					std::this_thread::sleep_for(std::chrono::seconds(8));
					SKSE::GetTaskInterface()->AddTask([rp] {
						std::scoped_lock l(g_lock);
						if (g_run.get() != rp) return;
						Enqueue(RJ("OpenConfig", {}, [rp] {
							if (g_run.get() == rp) StartValues();
						}));
					});
				}).detach();
			}));
		}

		void StartValues()
		{
			if (!g_run) return;
			auto& r = *g_run;
			// a start button may have added pages
			r.modPages.clear();
			if (auto p = r.obj->GetProperty("Pages")) r.modPages = Strings(p);
			r.pages.clear();
			r.pi = 0;
			if (!r.skipValues) {
				const auto& m = r.want[r.mi];
				const bool  fresh = Fresh(m);
				std::vector<std::string> same;  // pages with nothing to change in a fresh game
				for (auto& e : m.entries) {
					if (e.type == kText || std::find(r.pages.begin(), r.pages.end(), e.page) != r.pages.end() ||
					    std::find(same.begin(), same.end(), e.page) != same.end()) continue;
					if (fresh && AllNewGameValues(m, &e.page)) {
						same.push_back(e.page);
						for (auto& x : m.entries) r.checked += x.page == e.page ? 1 : 0;
						continue;
					}
					r.pages.push_back(e.page);
				}
			}
			NextPage();
		}

		void OnButtonPage();

		// buttons first, in the order the user pressed them: a start/enable button makes the other options appear, a preset
		// button sets the values the user then changed
		void NextButton()
		{
			if (!g_run) return;
			auto& r = *g_run;
			if (r.buttons.empty()) {
				if (r.pressedHere) {
					r.pressedHere = false;
					ReopenThenValues();
				} else StartValues();
				return;
			}
			if (auto p = r.obj->GetProperty("Pages")) r.modPages = Strings(p);
			const auto page = r.want[r.mi].entries[r.buttons.front()].page;
			int        idx = -1;
			for (size_t i = 0; i < r.modPages.size(); ++i)
				if (r.modPages[i] == page) idx = static_cast<int>(i);
			Enqueue(RJ("SetPage", [page, idx] { return RE::MakeFunctionArguments(RE::BSFixedString(page), static_cast<std::int32_t>(idx)); }, [] { OnButtonPage(); }));
		}

		void OnButtonPage()
		{
			if (!g_run || g_run->buttons.empty()) return;
			auto&       r = *g_run;
			auto&       m = r.want[r.mi];
			const auto  e = m.entries[r.buttons.front()];
			r.buttons.pop_front();
			const auto  opts = ReadOpts(r.obj.get());
			int         found = -1, first = -1, n = 0;
			for (int i = 0; i < static_cast<int>(opts.size()); ++i) {
				if (opts[i].type != (e.menuIdx == kToggle ? kToggle : kText) || opts[i].text != e.text || (opts[i].flags & 3)) continue;
				if (first < 0) first = i;
				if (n++ == e.occ) {
					found = i;
					break;
				}
			}
			if (found < 0) found = first;
			if (found < 0) {
				logger::info("restore {}: button '{}' not shown (mod already started?)", m.name, e.text);
				NextButton();
				return;
			}
			if (r.bmode != 'a') {
				logger::info("restore {}: button '{}' shown, mode '{}' - not pressed, values skipped", m.name, e.text, r.bmode);
				if (r.bmode == 's') r.selfStart.push_back(Tr(m.name));
				r.skipValues = true;
				r.buttons.clear();
				StartValues();
				return;
			}
			logger::info("restore {}: press button '{}'", m.name, e.text);
			Touch(m.script, m.name);
			r.pressed++;
			if (r.startPress) {
				// found by the scan: remembered like a button the user pressed, so the next new game starts it too
				Store::Record(m.script, m.name, e, false);
				r.started.push_back(Tr(m.name));
			}
			if (e.menuIdx != kToggle) r.pressedHere = true;  // a start button (not a preset checkbox): reopen before the values
			const int idx = found;
			auto*     rp = g_run.get();
			g_btnPressNext = true;
			Enqueue(RJ("SelectOption", [idx] { return IntArg(idx); }, [rp] {
				// give a started mod a moment to build its pages (quests starting, properties filled)
				std::thread([rp] {
					std::this_thread::sleep_for(std::chrono::seconds(2));
					SKSE::GetTaskInterface()->AddTask([rp] {
						std::scoped_lock l(g_lock);
						if (g_run.get() == rp) NextButton();
					});
				}).detach();
			}));
		}

		void NextMod()
		{
			while (g_run) {
				auto& r = *g_run;
				const size_t total = r.kind == RunKind::kDump || r.kind == RunKind::kStartScan ? r.configs.size() : r.want.size();
				if (r.mi >= total) {
					Finish();
					return;
				}
				Progress();
				if (r.kind == RunKind::kDump) {
					auto& c = r.configs[r.mi];
					if (IsProgressList(c.script)) {
						logger::info("dump: {} is a progress list - not saved", c.name);
						r.mi++;
						continue;
					}
					r.obj = c.obj;
					r.want.push_back({ c.script, c.name, Store::Buttons(c.script, c.name) });  // remembered buttons first
				} else if (r.kind == RunKind::kStartScan) {
					// only mods whose start is not known yet and that the user did not leave out
					auto& c = r.configs[r.mi];
					if (IsProgressList(c.script) || Store::ButtonCount(c.script, c.name) > 0 || Store::IsExcluded(c.script, c.name) ||
					    Store::ButtonMode(c.script, c.name) != 'a') {
						r.mi++;
						continue;
					}
					if (!r.manual && Store::NoStartKnown(c.script, c.name)) {  // an earlier new game showed: no start button
						r.knownNoStart++;
						r.mi++;
						continue;
					}
					r.scanned.push_back(Store::Key(c.script, c.name));
					r.obj = c.obj;
				} else {
					auto& m = r.want[r.mi];
					if (IsProgressList(m.script)) {
						logger::info("restore: {} is a progress list - skipped", m.name);
						r.mi++;
						continue;
					}
					if (Fresh(m) && AllNewGameValues(m, nullptr)) {  // fresh game: every saved value is there already
						r.checked += static_cast<int>(m.entries.size());
						r.skippedFresh++;
						r.mi++;
						continue;
					}
					auto  c = FindConfig(r.configs, m.script, m.name);
					if (!c) {
						logger::warn("restore: menu {} ({}) not found", m.name, m.script);
						r.missing.push_back(Tr(m.name));
						r.missingMods.push_back(m);
						r.mi++;
						continue;
					}
					r.obj = c->obj;
				}
				Enqueue(RJ("OpenConfig", {}, [] { OnOpened(); }));
				return;
			}
		}

		bool Differs(const Option& o, const Store::Entry& e)
		{
			switch (e.type) {
			case kMenu:
			case kInput:
				return o.str != e.str;
			default:
				return std::fabs(o.num - e.num) > 0.0001f;
			}
		}

		void DumpMenus()
		{
			if (!g_run) return;
			auto& r = *g_run;
			if (r.menus.empty()) {
				r.pi++;
				NextPage();
				return;
			}
			const int idx = r.menus.front();
			r.menus.pop_front();
			Enqueue(RJ("RequestMenuDialogData", [idx] { return IntArg(idx); }, [idx] {
				if (!g_run) return;
				auto p = Ints(Var(g_run->obj.get(), "_menuParams"));
				auto& es = g_run->want.back().entries;
				// the entry for this option is the one with menuIdx == -(idx+2) (placeholder set below)
				for (auto& e : es)
					if (e.menuIdx == -(idx + 2)) e.menuIdx = p.empty() ? -1 : p[0];
				DumpMenus();
			}));
		}

		void OnPage()
		{
			if (!g_run) return;
			auto&      r = *g_run;
			const auto opts = ReadOpts(r.obj.get());
			const auto& page = r.pages[r.pi];
			if (r.kind == RunKind::kStartScan) {
				const auto& c = r.configs[r.mi];
				for (int i = 0; i < static_cast<int>(opts.size()); ++i) {
					if (!StartCandidate(opts, i, c.name)) continue;
					const auto& o = opts[i];
					Store::Entry e{ page, o.text, Occurrence(opts, i), kText, 0.0f, o.str, o.type == kToggle ? static_cast<int>(kToggle) : -1 };
					logger::info("start scan: {} waits for '{}' ('{}') on page '{}'", Tr(c.name), Tr(o.text), Tr(o.str), page);
					r.want.push_back({ c.script, c.name, { e } });
					r.pi = r.pages.size();  // one start option per mod
					break;
				}
				if (r.pi < r.pages.size()) r.pi++;
				NextPage();
				return;
			}
			if (r.kind == RunKind::kDump) {
				auto& m = r.want.back();
				r.menus.clear();
				for (int i = 0; i < static_cast<int>(opts.size()); ++i) {
					auto& o = opts[i];
					if (!Storable(o.type) || (o.flags & 2)) continue;
					Store::Entry e{ page, o.text, Occurrence(opts, i), o.type, o.num, o.str, -1 };
					if (o.type == kMenu && !(o.flags & 1)) {
						e.menuIdx = -(i + 2);  // placeholder until RequestMenuDialogData tells the index
						r.menus.push_back(i);
					}
					m.entries.push_back(std::move(e));
				}
				if (m.entries.size() >= 300 && std::all_of(m.entries.begin(), m.entries.end(), [](const Store::Entry& x) { return x.type == kToggle; })) {
					std::string k = m.script;
					std::transform(k.begin(), k.end(), k.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
					g_progressLists.insert(k);
					logger::info("dump: {} has {} toggles and nothing else - progress list, not saved", m.name, m.entries.size());
					m.entries.clear();
					r.menus.clear();
					r.pi = r.pages.size() - 1;  // DumpMenus moves on to the next page = CloseConfig
				}
				DumpMenus();
				return;
			}
			auto& m = r.want[r.mi];
			if (!r.pageChanged && Fresh(m)) {  // first read of this page in a fresh game: remember how it looks
				std::vector<Store::Entry> vals;
				for (int i = 0; i < static_cast<int>(opts.size()); ++i)
					if (Storable(opts[i].type) && !(opts[i].flags & 2)) vals.push_back({ page, opts[i].text, Occurrence(opts, i), opts[i].type, opts[i].num, opts[i].str, -1 });
				Store::LearnNewGamePage(m.script, m.name, page, vals);
			}
			while (!r.pending.empty()) {
				const size_t idxE = r.pending.front();
				const auto&  e = m.entries[idxE];
				r.pending.pop_front();
				int found = -1, n = 0;
				for (int i = 0; i < static_cast<int>(opts.size()); ++i)
					if (opts[i].type == e.type && opts[i].text == e.text && n++ == e.occ) {
						found = i;
						break;
					}
				r.checked++;
				if (found < 0) {
					if (!r.retried) {  // a change made on this page may still show it (e.g. an "enable" toggle)
						r.checked--;
						r.retry.push_back(idxE);
						continue;
					}
					logger::warn("restore {}: option '{}' on page '{}' not found", m.name, e.text, e.page);
					r.notFoundMods.insert(r.mi);
					r.failed++;
					continue;
				}
				const auto& o = opts[found];
				if (!Differs(o, e)) continue;
				if (o.flags & 1) {
					logger::warn("restore {}: option '{}' is disabled", m.name, e.text);
					r.failed++;
					continue;
				}
				const int idx = found;
				auto      again = [] {
                    if (g_run) VisitPage();  // re-read the page: the change may have moved or reset options
				};
				logger::info("restore {}: '{}' {} {} -> {} {}", m.name, e.text, o.num, o.str, e.num, e.str);
				Touch(m.script, m.name);
				r.changed++;
				r.pageChanged = true;
				// a toggle may show/hide options: re-read before the next one. Value options (slider, menu, color, key,
				// text) do not move anything - set them one after the other and read the page once at the end.
				const bool batch = e.type != kToggle;
				const std::function<void()> next = batch ? std::function<void()>{} : std::function<void()>(again);
				switch (e.type) {
				case kToggle:
					Enqueue(RJ("SelectOption", [idx] { return IntArg(idx); }, again));
					break;
				case kSlider:
					{
						const float val = e.num;
						Enqueue(RJ("RequestSliderDialogData", [idx] { return IntArg(idx); }, {}));
						Enqueue(RJ("SetSliderValue", [val] { return RE::MakeFunctionArguments(static_cast<float>(val)); }, next));
					}
					break;
				case kMenu:
					if (e.menuIdx < 0 && e.str.empty()) {
						logger::warn("restore {}: menu '{}' has no saved index", m.name, e.text);
						r.changed--;
						r.failed++;
						continue;
					} else {
						// The entry is found by its text in the current list; the saved index only if the text is not
						// there. Some mods report a wrong start index (22.12.: Sunhelm "Enabled" saved as 0 = "Disabled").
						auto sel = std::make_shared<int>(e.menuIdx);
						Enqueue(RJ("RequestMenuDialogData", [idx] {
							g_menuOptions.clear();
							return IntArg(idx);
						}, [sel, want = e.str, mod = m.name, text = e.text, helperList = HelperMenuEntries(g_run && g_run->obj ? g_run->obj.get() : nullptr, m.name, page, opts, idx)] {
							auto list = g_menuOptions;
							if (list.empty() && g_run && g_run->obj)
								if (auto prop = g_run->obj->GetProperty("MostRecentlyConfiguredMenuDialogOptions")) list = Strings(prop);
							if (list.empty()) list = helperList;  // MCM Helper: entries from its config.json
							int byText = -1;
							for (size_t i = 0; i < list.size() && byText < 0; ++i)
								if (list[i] == want) byText = static_cast<int>(i);
							for (size_t i = 0; i < list.size() && byText < 0; ++i)
								if (Tr(list[i]) == Tr(want)) byText = static_cast<int>(i);
							if (byText >= 0 && byText != *sel) logger::info("restore {}: menu '{}' entry '{}' is index {} (saved {})", mod, text, want, byText, *sel);
							if (byText >= 0) *sel = byText;
							// The list is known but the saved entry is not in it: the saved index belongs to another list
							// (29.12.: TNG race groups, each with its own list; index 6 into a shorter list crashed
							// TheNewGentleman.dll in SetRgAddon). Keep what the mod has.
							else if (!list.empty()) *sel = -1;
							if (*sel < 0 && g_run && g_run->obj) {
								auto p = Ints(Var(g_run->obj.get(), "_menuParams"));
								*sel = p.empty() ? 0 : p[0];  // not found: keep what the mod has
								logger::warn("restore {}: menu '{}' has no entry '{}' - unchanged", mod, text, want);
							}
						}));
						Enqueue(RJ("SetMenuIndex", [sel] { return IntArg(*sel < 0 ? 0 : *sel); }, next));
					}
					break;
				case kColor:
					{
						const int col = static_cast<int>(e.num);
						Enqueue(RJ("RequestColorDialogData", [idx] { return IntArg(idx); }, {}));
						Enqueue(RJ("SetColorValue", [col] { return IntArg(col); }, next));
					}
					break;
				case kKeymap:
					{
						const int code = static_cast<int>(e.num);
						Enqueue(RJ("RemapKey", [idx, code] { return RE::MakeFunctionArguments(static_cast<std::int32_t>(idx), static_cast<std::int32_t>(code), RE::BSFixedString(""), RE::BSFixedString("")); }, next));
					}
					break;
				case kInput:
					{
						const auto text = e.str;
						Enqueue(RJ("RequestInputDialogData", [idx] { return IntArg(idx); }, {}));
						Enqueue(RJ("SetInputText", [text] { return RE::MakeFunctionArguments(RE::BSFixedString(text)); }, next));
					}
					break;
				default:
					r.changed--;
					continue;
				}
				if (batch) continue;
				return;  // continues in 'again'
			}
			if (r.pageChanged && !r.retried) {
				// once after the changes: read the page again, check what was set and look for options a change revealed
				r.retried = true;
				r.pageChanged = false;
				r.pending.assign(r.retry.begin(), r.retry.end());
				r.retry.clear();
				VisitPage();
				return;
			}
			for (auto i : r.retry) {
				logger::warn("restore {}: option '{}' on page '{}' not found", m.name, m.entries[i].text, m.entries[i].page);
				r.notFoundMods.insert(r.mi);
				r.checked++;
				r.failed++;
			}
			r.retry.clear();
			r.pi++;
			NextPage();
		}

		// A mod asks a question (SkyUI ShowMessage) during a background run. Never answer blindly with OK: on 21.12. a
		// blind OK made Magic Duel: Reborn restart itself during a profile save. Reading (open, page, menu list): answer
		// No/Cancel, the run only looks. Applying a saved value: answer OK, the user confirmed it when they set it.
		void OnRunMessage(const std::string& text)
		{
			const bool apply = g_run && g_run->kind != RunKind::kDump &&
			                   (g_runningFn == "SelectOption" || g_runningFn == "SetSliderValue" || g_runningFn == "SetMenuIndex" ||
			                    g_runningFn == "SetColorValue" || g_runningFn == "RemapKey" || g_runningFn == "SetInputText");
			std::string mod = g_run && g_run->obj ? String(g_run->obj->GetProperty("ModName")) : std::string();
			logger::info("  {} asks during {}: \"{}\" -> {}", Tr(mod), g_runningFn, Tr(text), apply ? "OK" : "Cancel");
			const float answer = apply ? 1.0f : 0.0f;
			SKSE::GetTaskInterface()->AddTask([answer] {
				SKSE::ModCallbackEvent ev{ RE::BSFixedString("SKICP_messageDialogClosed"), RE::BSFixedString(""), answer, nullptr };
				SKSE::GetModCallbackEventSource()->SendEvent(&ev);
			});
		}

		// a background call that does not come back within 20 s (e.g. the mod waits for a game message box or in a
		// Utility.Wait): give up on this menu and go on with the next one, so one mod cannot stop the whole run
		// A click must never block the menu: a mod script that does not answer (21.12.: Skyrim Wayshrines OnPageReset
		// errored and its SetPage never returned) kept every later page waiting. Give up after 10 s, drop that mod's
		// queued calls and say so; the late answer is ignored by the generation check in RunNext.
		void UserWatchdog(std::uint64_t gen, const std::string& fn, ObjPtr obj)
		{
			std::thread([gen, fn, obj] {
				std::this_thread::sleep_for(std::chrono::seconds(10));
				SKSE::GetTaskInterface()->AddTask([gen, fn, obj] {
					std::scoped_lock l(g_lock);
					if (!g_running || g_jobGen != gen) return;
					const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
					if (g_msgOpen || nowMs - g_msgAnswered < 10000) {  // waits for / just got the user's answer to the mod's question, not a hang
						UserWatchdog(gen, fn, obj);
						return;
					}
					// A click whose script waits with Utility.Wait (Bathing in Skyrim: "Exit the MCM to finalize
					// initialization" - it enables itself inside OnOptionSelect). Wait does not run while a menu is open;
					// in SkyUI the user closes the journal. Do the same: hide the menu, let the game run, show it again
					// when the call has finished (RunNext), at most 2 minutes.
					if (fn == "SelectOption" && g_menuWaitGen != gen && View::IsOpen()) {
						g_menuWaitGen = gen;
						g_menuWaitStart = Clock::now();
						std::string mod;
						for (auto& c : g_configs)
							if (c.obj.get() == obj.get()) mod = Tr(c.name);
						logger::info("  SelectOption of {} waits - menu closed until it is done", mod);
						View::Hide();
						Notify(("MCM Replacer: " + mod + " is working, the menu will be back in a moment.").c_str());
						UserWatchdog(gen, fn, obj);
						return;
					}
					if (g_menuWaitGen == gen && Clock::now() - g_menuWaitStart < std::chrono::minutes(2)) {
						UserWatchdog(gen, fn, obj);
						return;
					}
					if (g_menuWaitGen == gen) g_menuWaitGen = 0;
					g_running = false;
					g_runningObj.reset();
					std::erase_if(g_jobs, [&obj](const Job& j) { return !j.watch && j.obj.get() == obj.get(); });
					std::string mod;
					for (auto& c : g_configs)
						if (c.obj.get() == obj.get()) mod = c.name;
					logger::error("  {} hangs at {} (10 s) - given up, menu stays usable", fn, mod);
					if (!mod.empty() && g_lastMod == mod) g_lastMod.clear();  // do not reopen it next time
					View::Js(std::format("mcm.stuck({});", Q(Tr(mod.empty() ? std::string("The mod") : mod) + " is not responding (" + fn + "). Other mods can still be used.")));
					RunNext();
				});
			}).detach();
		}

		void Watchdog(std::uint64_t gen, const std::string& fn)
		{
			std::thread([gen, fn] {
				std::this_thread::sleep_for(std::chrono::seconds(20));
				SKSE::GetTaskInterface()->AddTask([gen, fn] {
					std::scoped_lock l(g_lock);
					if (!g_running || g_jobGen != gen) return;
					// a start button: the mod enables itself inside the click (BiS: question, then Utility.Wait loops)
					if (g_btnPressGen == gen && Clock::now() - g_btnPressStart < std::chrono::minutes(2)) {
						logger::info("  {} still working (start button) - waiting", fn);
						// Utility.Wait does not run while our menu is open (22.12.: BiS waited 2 min during a profile load
						// started from the menu): step aside like for a user click, the menu comes back when the call ends
						if (fn == "SelectOption" && g_menuWaitGen != gen && View::IsOpen()) {
							g_menuWaitGen = gen;
							g_menuWaitStart = Clock::now();
							logger::info("  start button waits - menu closed until it is done");
							View::Hide();
							Notify("MCM Replacer: a mod is starting, the menu will be back in a moment.");
						}
						Watchdog(gen, fn);
						return;
					}
					if (g_menuWaitGen == gen) {  // given up while the menu stepped aside: bring it back
						g_menuWaitGen = 0;
						SKSE::GetTaskInterface()->AddTask([] { View::Show(); });
					}
					g_running = false;
					g_runningObj.reset();
					std::erase_if(g_jobs, [](const Job& j) { return j.watch; });
					if (!g_run) {
						RunNext();
						return;
					}
					std::string mod = g_run->obj ? Tr(String(g_run->obj->GetProperty("ModName"))) : std::string();
					if (fn == "CloseConfig") {
						// everything of this menu is read/applied already; only its close handler waits
						logger::warn("  CloseConfig hangs at {} (20 s) - going on", mod);
					} else {
						logger::error("  {} hangs at {} (20 s) - menu skipped", fn, mod);
						g_run->hung.push_back(mod);
						// restore / start profile: a menu that is still busy setting itself up gets the second try too
						if (g_run->kind == RunKind::kAuto && g_run->mi < g_run->want.size()) g_run->missingMods.push_back(g_run->want[g_run->mi]);
						if (g_run->kind == RunKind::kDump && !g_run->want.empty()) g_run->want.pop_back();  // incomplete
					}
					g_run->mi++;
					NextMod();
					RunNext();
				});
			}).detach();
		}

		bool BeginRun(RunKind kind)
		{
			if (g_run) {
				View::Js("mcm.runInfo('Another run is still going, please wait.', true);");
				return false;
			}
			Hook::Install();  // questions of the mods (ShowMessage) must reach us also before the menu was ever opened
			g_run = std::make_unique<Run>();
			g_bgRun = true;
			g_run->kind = kind;
			g_run->t0 = Clock::now();
			g_run->configs = ScanConfigs();
			return true;
		}
	}

	// ---------- look: themes/*.css next to the view, the choice in theme.txt ----------
	std::vector<std::string> Themes()
	{
		std::vector<std::string> out;
		std::error_code          ec;
		for (auto& e : std::filesystem::directory_iterator("Data/PrismaUI/views/MCMReplacer/themes", ec)) {
			if (!e.is_regular_file() || e.path().extension() != L".css") continue;
			if (auto s = SKSE::stl::utf16_to_utf8(e.path().stem().wstring()); s && !s->empty()) out.push_back(*s);
		}
		std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
		return out;
	}

	void OnHelperMenuOptions(const void* config, const std::string& id, std::vector<std::string> options)
	{
		if (!config || id.empty()) return;
		logger::info("MCM Helper: a mod set {} entries for menu '{}'", options.size(), id);
		std::scoped_lock l(g_helperLock);
		g_helperMenus[{ config, id }] = std::move(options);
	}

	// ---------- language: own files (lang\*.js, lang\<LANG>.json/.txt) and the Polyglot translation framework ----------
	// The choice lives in MCMReplacer\lang.txt (as in 1.0.9: empty = English). With the framework installed and on, it
	// is the framework's setting for "MCMReplacer" too, so F1 > Polyglot and this menu show the same.
	// Order per spec: own/external file (lang\*) -> framework file -> English.
	namespace Lang
	{
		constexpr const char* kViewDir = "Data/PrismaUI/views/MCMReplacer/lang";
		constexpr const char* kMod = "MCMReplacer";
		Polyglot::IV1* g_tf = nullptr;

		std::string Upper(std::string s)
		{
			std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
			return s;
		}
		std::string Norm(std::string s)  // upper case, trimmed; "" -> ENGLISH (1.0.9: empty lang.txt = English)
		{
			while (!s.empty() && (s.back() == '\r' || s.back() == ' ' || s.back() == '\n')) s.pop_back();
			s = Upper(s);
			return s.empty() ? std::string("ENGLISH") : s;
		}
		bool FwOn() { return g_tf && g_tf->IsEnabled(); }

		// "_name" of a .json (  "_name": "Français"  ) or .txt (  _name<TAB>Français  ), "" if none
		std::string ShownName(const std::filesystem::path& f, bool js)
		{
			std::string   head(4096, '\0');
			std::ifstream in(f, std::ios::binary);
			in.read(head.data(), head.size());
			head.resize(static_cast<size_t>(in.gcount()));
			if (head.size() >= 2 && static_cast<unsigned char>(head[0]) == 0xFF && static_cast<unsigned char>(head[1]) == 0xFE) {  // UTF-16 .txt
				std::wstring w(reinterpret_cast<const wchar_t*>(head.data() + 2), (head.size() - 2) / 2);
				head = SKSE::stl::utf16_to_utf8(w).value_or("");
			}
			const char* key = js ? "name:" : "_name";
			auto        k = head.find(key);
			if (k == std::string::npos) return {};
			const auto eol = head.find('\n', k);
			auto       line = head.substr(k + std::strlen(key), eol == std::string::npos ? std::string::npos : eol - k - std::strlen(key));
			if (auto t = line.find('\t'); !js && t != std::string::npos && line.find('"') == std::string::npos) {
				line = line.substr(t + 1);
				while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
				return line.size() < 40 ? line : std::string();
			}
			auto q1 = line.find('"');
			if (js || line.find(':') != std::string::npos) {
				if (!js) q1 = line.find('"', line.find(':'));
				auto q2 = q1 == std::string::npos ? q1 : line.find('"', q1 + 1);
				if (q2 != std::string::npos && q2 - q1 > 1 && q2 - q1 < 40) return line.substr(q1 + 1, q2 - q1 - 1);
			}
			return {};
		}

		struct Entry
		{
			std::string code, shown;
			std::string js;              // own lang\<js>.js
			std::filesystem::path data;  // own lang\<CODE>.json / .txt
			bool fw = false;             // the framework has a file for it
		};

		std::string Pretty(const std::string& code)
		{
			auto t = code.substr(1);
			std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return code.substr(0, 1) + t;
		}

		std::vector<Entry> List()
		{
			std::map<std::string, Entry> m;
			std::error_code              ec;
			for (auto& f : std::filesystem::directory_iterator(kViewDir, ec)) {
				if (!f.is_regular_file()) continue;
				const auto ext = Upper(SKSE::stl::utf16_to_utf8(f.path().extension().wstring()).value_or(""));
				if (ext != ".JS" && ext != ".JSON" && ext != ".TXT") continue;
				const auto stem = SKSE::stl::utf16_to_utf8(f.path().stem().wstring()).value_or("");
				const auto code = Upper(stem);
				if (code.empty() || code == "ENGLISH" || code == "AUTO") continue;
				auto& e = m[code];
				e.code = code;
				if (ext == ".JS") e.js = stem;
				else if (e.data.empty() || ext == ".TXT") e.data = f.path();  // .txt wins over .json
				if (e.shown.empty()) e.shown = ShownName(f.path(), ext == ".JS");
			}
			if (g_tf)
				g_tf->GetAvailable(kMod, [](const char* code, const char* name, void* u) {
					auto& e = (*static_cast<std::map<std::string, Entry>*>(u))[code];
					e.code = code;
					e.fw = true;
					if (e.shown.empty()) e.shown = name;
				}, &m);
			std::vector<Entry> v;
			for (auto& [k, e] : m) {
				if (e.shown.empty()) e.shown = Pretty(e.code);
				v.push_back(std::move(e));
			}
			std::sort(v.begin(), v.end(), [](const Entry& a, const Entry& b) { return _stricmp(a.shown.c_str(), b.shown.c_str()) < 0; });
			return v;
		}

		std::string Choice()  // AUTO, ENGLISH or a code
		{
			std::string   v;
			std::ifstream f(Store::Dir() / "lang.txt");
			std::getline(f, v);
			return Norm(v);
		}
		bool HasChoice()
		{
			std::error_code ec;
			return std::filesystem::exists(Store::Dir() / "lang.txt", ec);
		}
		void WriteChoice(const std::string& code)
		{
			std::error_code ec;
			std::filesystem::create_directories(Store::Dir(), ec);
			std::ofstream f(Store::Dir() / "lang.txt", std::ios::trunc);
			f << (code == "ENGLISH" ? std::string() : code) << "\n";  // empty = English, readable by 1.0.9
		}

		std::string GameLanguage()
		{
			if (auto ini = RE::INISettingCollection::GetSingleton())
				if (auto st = ini->GetSetting("sLanguage:General"); st && st->GetType() == RE::Setting::Type::kString && st->GetString())
					return Norm(st->GetString());
			return "ENGLISH";
		}

		// .json as it is; .txt (English<TAB>translation, UTF-8 or UTF-16 with BOM, \n = line break) as a JSON object
		std::string TableJson(const std::filesystem::path& f)
		{
			std::ifstream in(f, std::ios::binary);
			std::string   raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			if (raw.size() >= 2 && static_cast<unsigned char>(raw[0]) == 0xFF && static_cast<unsigned char>(raw[1]) == 0xFE) {
				std::wstring w(reinterpret_cast<const wchar_t*>(raw.data() + 2), (raw.size() - 2) / 2);
				raw = SKSE::stl::utf16_to_utf8(w).value_or("");
			} else if (raw.size() >= 3 && static_cast<unsigned char>(raw[0]) == 0xEF && static_cast<unsigned char>(raw[1]) == 0xBB && static_cast<unsigned char>(raw[2]) == 0xBF)
				raw.erase(0, 3);
			if (Upper(SKSE::stl::utf16_to_utf8(f.extension().wstring()).value_or("")) == ".JSON") return raw;
			auto unesc = [](std::string t) {
				for (size_t k; (k = t.find("\\n")) != std::string::npos;) t.replace(k, 2, "\n");
				return t;
			};
			std::string j = "{", line;
			std::istringstream ss(raw);
			bool first = true;
			while (std::getline(ss, line)) {
				if (!line.empty() && line.back() == '\r') line.pop_back();
				const auto t = line.find('\t');
				if (line.empty() || line[0] == '#' || t == std::string::npos) continue;
				j += (first ? "" : ",") + Q(unesc(line.substr(0, t))) + ":" + Q(unesc(line.substr(t + 1)));
				first = false;
			}
			return j + "}";
		}
	}

	void SendLangs()
	{
		using namespace Lang;
		const auto list = List();
		const auto choice = Choice();
		auto own = [&](const std::string& c) { auto it = std::find_if(list.begin(), list.end(), [&](const Entry& e) { return e.code == c; }); return it != list.end() && (!it->js.empty() || !it->data.empty()) ? &*it : nullptr; };
		const Entry* use = nullptr;  // own/external file
		std::string  fwCode;         // else the framework's table
		const auto   want = choice == "AUTO" ? GameLanguage() : choice;
		if (want != "ENGLISH") use = own(want);
		if (!use && FwOn()) {
			std::string l = g_tf->GetLanguage(kMod);
			if (l != "ENGLISH" && l != "OFF" && (choice == "AUTO" || l == choice)) fwCode = l;
		}
		if (g_tf)  // F1 > Polyglot tells why its choice does not show here
			g_tf->SetExternalNote(kMod, use ? std::format("own file lang\\{} has priority", use->js.empty() ? use->data.filename().string() : use->js + ".js").c_str() : nullptr);
		std::string j = "[";
		for (size_t i = 0; i < list.size(); ++i) j += (i ? ",[" : "[") + Q(list[i].code) + "," + Q(list[i].shown) + "]";
		std::string all = "null";  // "All mods" row: only with the framework on
		if (FwOn()) {
			std::string a = "[";
			g_tf->GetAvailable(nullptr, [](const char* code, const char* name, void* u) {
				auto& s = *static_cast<std::string*>(u);
				s += (s.size() > 1 ? ",[" : "[") + Q(code) + "," + Q(name) + "]";
			}, &a);
			all = std::format("{{list:{}],setting:{}}}", a, Q(g_tf->GetSetting(nullptr)));
		}
		View::Js(std::format("mcm.langs({}],{},{});", j, Q(choice), all));
		if (use && !use->js.empty()) View::Js(std::format("mcm.useLang({},{},'');", Q(use->code), Q(use->js)));
		else if (use) View::Js(std::format("mcm.useLang({},'',{});", Q(use->code), Q(TableJson(use->data))));
		else if (!fwCode.empty()) View::Js(std::format("mcm.useLang({},'',{});", Q(fwCode), Q(g_tf->GetTableJson(kMod))));
		else View::Js("mcm.useLang('','','');");
	}

	// main thread: once after Register, then on every change made in the framework's menu (or "All mods")
	void OnFrameworkLanguage(const char*, const char* language, void*)
	{
		if (std::string(language) != "OFF" && Lang::g_tf) Lang::WriteChoice(Lang::Norm(Lang::g_tf->GetSetting(Lang::kMod)));
		logger::info("language (framework): {}, choice {}", language, Lang::Choice());
		SendLangs();
	}

	// kPostLoad: find the Polyglot translation framework (soft dependency) and register this menu
	void LanguageInit()
	{
		Lang::g_tf = Polyglot::Get();
		if (!Lang::g_tf) {
			logger::info("language: Polyglot translation framework not installed, own choice only ({})", Lang::Choice());
			return;
		}
		// an existing choice (1.0.9) wins once over the framework's default
		if (Lang::HasChoice() && Lang::g_tf->IsEnabled() && Lang::Norm(Lang::g_tf->GetSetting(Lang::kMod)) != Lang::Choice())
			Lang::g_tf->SetLanguage(Lang::kMod, Lang::Choice().c_str());
		Lang::g_tf->Register(Lang::kMod, "MCM Replacer", nullptr, OnFrameworkLanguage, nullptr);
		logger::info("language: registered with the Polyglot translation framework");
	}

	void SendThemes()
	{
		std::string   cur;
		std::ifstream f(Store::Dir() / "theme.txt");
		if (std::getline(f, cur) && !cur.empty() && cur.back() == '\r') cur.pop_back();
		auto        list = Themes();
		std::string j = "[";
		for (size_t i = 0; i < list.size(); ++i) j += (i ? "," : "") + Q(list[i]);
		View::Js(std::format("mcm.themes({}],{});", j, Q(cur)));
		int           ts = 100;
		std::ifstream t(Store::Dir() / "textsize.txt");
		t >> ts;
		View::Js(std::format("mcm.textsize({});", ts));
		SendLangs();
	}

	void SetTheme(const std::string& name)
	{
		std::error_code ec;
		std::filesystem::create_directories(Store::Dir(), ec);
		std::ofstream f(Store::Dir() / "theme.txt", std::ios::trunc);
		f << name << "\n";
		logger::info("look: {}", name.empty() ? "Default" : name);
	}

	void SendProfiles()
	{
		auto        list = Store::Profiles();
		std::string j = "[";
		for (size_t i = 0; i < list.size(); ++i) j += (i ? "," : "") + Q(list[i]);
		j += "]";
		auto autoSet = Store::AutoCopy();
		size_t n = 0;
		for (auto& m : autoSet) n += m.entries.size();
		// mods with saved settings (automatic or in the start profile) that are no longer installed: they can't be
		// picked in the list any more, so their "Forget saved" is offered here; otherwise every load says "Not found"
		std::scoped_lock l(g_lock);
		g_gone.clear();
		if (!g_configs.empty()) {  // only after a scan: before it every mod would look removed
			auto add = [](const Store::Mod& m, bool start) {
				if (FindConfig(g_configs, m.script, m.name)) return;
				for (auto& x : g_gone)
					if (x.script == m.script && x.name == m.name) {
						x.start = x.start || start;
						return;
					}
				g_gone.push_back({ m.script, m.name, start });
			};
			for (auto& m : autoSet) add(m, false);
			Store::Set startSet;
			if (const auto sp = Store::StartProfile(); !sp.empty() && Store::Load(Store::ProfilePath(sp), startSet))
				for (auto& m : startSet) add(m, true);
		}
		std::string gone = "[";
		for (size_t i = 0; i < g_gone.size(); ++i) gone += std::format("{}[{},{}]", i ? "," : "", QT(g_gone[i].name), g_gone[i].start ? "true" : "false");
		gone += "]";
		View::Js(std::format("mcm.profiles({},{},{},{},\"{}\",{});", j, autoSet.size(), n, Q(Store::StartProfile()), Store::StartMode(), gone));
	}

	// "Forget" for a removed mod: drop its saved settings and its part of the start profile
	void ForgetGone(int i)
	{
		std::scoped_lock l(g_lock);
		if (i < 0 || i >= static_cast<int>(g_gone.size())) return;
		const auto g = g_gone[i];
		Store::Forget(g.script, g.name);
		if (const auto sp = Store::StartProfile(); g.start && !sp.empty()) {
			Store::Set set;
			if (Store::Load(Store::ProfilePath(sp), set)) {
				std::erase_if(set, [&](const Store::Mod& m) { return m.script == g.script && m.name == g.name; });
				if (!Store::Save(Store::ProfilePath(sp), set)) logger::error("could not write start profile {}", sp);
			}
		}
		logger::info("forgot removed mod {} ({})", g.name, g.script);
		SendProfiles();
	}

	void StartDump(const std::string& name)
	{
		std::scoped_lock l(g_lock);
		if (!BeginRun(RunKind::kDump)) return;
		g_run->label = name;
		logger::info("profile save '{}': {} menus", name, g_run->configs.size());
		NextMod();
	}

	void StartProfileLoad(const std::string& name)
	{
		std::scoped_lock l(g_lock);
		Store::Set set;
		if (!Store::Load(Store::ProfilePath(name), set)) {
			View::Js(std::format("mcm.runInfo({},true);", Q("Profile \"" + name + "\" not found.")));
			return;
		}
		if (!BeginRun(RunKind::kProfileLoad)) return;
		g_run->label = name;
		g_run->manual = true;
		g_run->want = std::move(set);
		logger::info("profile load '{}': {} menus", name, g_run->want.size());
		NextMod();
	}

	void StartAutoRestore(bool manual)
	{
		std::scoped_lock l(g_lock);
		auto set = Store::AutoCopy();
		std::erase_if(set, [](const Store::Mod& m) { return m.entries.empty() || Store::IsExcluded(m.script, m.name); });
		if (set.empty()) {
			logger::info("auto restore: nothing saved");
			if (manual) View::Js("mcm.runInfo('No saved settings.', false);");
			else ScheduleScan(15);
			return;
		}
		if (!BeginRun(RunKind::kAuto)) return;
		g_run->manual = manual;
		g_run->want = std::move(set);
		logger::info("auto restore: {} menus", g_run->want.size());
		NextMod();
	}

	// new game: the start profile, in the background, without the menu; then the automatic set on top
	void StartStartProfile()
	{
		std::scoped_lock l(g_lock);
		const auto name = Store::StartProfile();
		Store::Set set;
		if (name.empty() || !Store::Load(Store::ProfilePath(name), set)) {
			logger::warn("start profile '{}' not found - automatic set only", name);
			if (!name.empty()) Notify(("MCM Replacer: start profile \"" + name + "\" not found.").c_str());
			StartAutoRestore(false);
			return;
		}
		if (!BeginRun(RunKind::kProfileLoad)) return;
		g_run->label = name;
		g_run->startProfile = true;
		g_run->want = std::move(set);
		logger::info("start profile '{}': {} menus", name, g_run->want.size());
		Notify(("MCM Replacer: loading start profile \"" + name + "\" in the background.").c_str());
		NextMod();
	}

	void StartProfileRetry(Store::Set set)
	{
		std::scoped_lock l(g_lock);
		if (!BeginRun(RunKind::kProfileLoad)) return;
		g_run->label = Store::StartProfile();
		g_run->startProfile = true;
		g_run->retryPass = true;
		g_run->want = std::move(set);
		logger::info("start profile, second try: {} menus", g_run->want.size());
		NextMod();
	}

	void StartAutoRetry(Store::Set set)
	{
		std::scoped_lock l(g_lock);
		if (!BeginRun(RunKind::kAuto)) return;
		g_run->retryPass = true;
		g_run->want = std::move(set);
		logger::info("auto restore, second try: {} menus", g_run->want.size());
		NextMod();
	}

	// ---------- start buttons: mods that wait for a start (Off / Ask / Auto, see Store::StartMode) ----------
	void StartScan(bool manual)
	{
		std::scoped_lock l(g_lock);
		if (!BeginRun(RunKind::kStartScan)) return;
		g_run->manual = manual;
		logger::info("start scan: {} menus{}", g_run->configs.size(), manual ? " (asked by the user)" : "");
		NextMod();
	}

	void StartPress(Store::Set set, bool manual)
	{
		std::scoped_lock l(g_lock);
		if (set.empty() || !BeginRun(RunKind::kAuto)) return;
		g_run->manual = manual;
		g_run->retryPass = true;  // no second pass: a button that is gone means the mod has started meanwhile
		g_run->startPress = true;
		g_run->want = std::move(set);
		logger::info("pressing start buttons of {} mods", g_run->want.size());
		NextMod();
	}

	void ShowOffer()
	{
		if (g_offer.empty() || !View::IsOpen()) return;
		std::string j = "[";
		for (size_t i = 0; i < g_offer.size(); ++i) {
			auto& e = g_offer[i].entries.front();
			j += (i ? "," : "") + std::format("[{},{},{}]", QT(g_offer[i].name), QT(e.text), e.menuIdx == kToggle ? std::string("\"\"") : QT(e.str));
		}
		View::Js("mcm.startOffer(" + j + "]);");
	}

	void OfferStarts(Store::Set set, bool manual)
	{
		if (set.empty()) {
			if (manual && View::IsOpen()) View::Js("mcm.runInfo('No mod found that waits for its start button.', false);");
			return;
		}
		if (!manual && Store::StartMode() == 'a') {
			auto s = std::make_shared<Store::Set>(std::move(set));
			SKSE::GetTaskInterface()->AddTask([s] { StartPress(std::move(*s), false); });
			return;
		}
		g_offer = std::move(set);
		if (View::IsOpen()) ShowOffer();
		else {
			const auto note = std::format("MCM Replacer: {} mods wait for their start button. Open Mod Settings to start them.", g_offer.size());
			SKSE::GetTaskInterface()->AddTask([note] { Notify(note.c_str()); });
		}
	}

	// once per new game, when no run is going and the character creation is closed
	void TryScan()
	{
		std::scoped_lock l(g_lock);
		if (!g_scanWanted || g_run || Store::StartMode() == 'o') return;
		auto ui = RE::UI::GetSingleton();
		if (ui && ui->IsMenuOpen("RaceSex Menu")) {
			g_scanPending = true;
			return;
		}
		g_scanWanted = false;
		StartScan(false);
	}

	void ScheduleScan(int seconds)
	{
		if (!g_scanWanted) return;
		std::thread([seconds] {
			std::this_thread::sleep_for(std::chrono::seconds(seconds));
			SKSE::GetTaskInterface()->AddTask([] { TryScan(); });
		}).detach();
	}

	// new game, character creation done: the start profile (the automatic set goes on top), or the automatic set alone
	void AfterCharacterCreation()
	{
		if (Store::StartProfile().empty()) StartAutoRestore(false);
		else StartStartProfile();
	}

	// configs are ready a few seconds after a load: saved game -> automatic set; new game -> start profile and automatic
	// set, but not during the character creation. Mods like Bathing in Skyrim are still setting themselves up then and do
	// not answer (22.12.: OpenConfig hung 20 s, the remembered start button was never pressed).
	void AfterLoadReady()
	{
		if (!g_newGame) {
			StartAutoRestore(false);
			return;
		}
		// the character creation may open only later (vanilla start: after the cart ride); mods that skip it get 10 min
		logger::info("new game: restore waits for the character creation");
		g_startPending = true;
		const auto gen = g_loadGen.load();
		std::thread([gen] {
			std::this_thread::sleep_for(std::chrono::minutes(10));
			SKSE::GetTaskInterface()->AddTask([gen] {
				if (g_loadGen != gen || !g_startPending) return;
				auto ui = RE::UI::GetSingleton();
				if (ui && ui->IsMenuOpen("RaceSex Menu")) return;  // still creating the character: its close starts it
				g_startPending = false;
				logger::info("new game: no character creation after 10 min - restoring now");
				AfterCharacterCreation();
			});
		}).detach();
	}

	void OnGameLoading(bool newGame)
	{
		std::scoped_lock l(g_lock);
		g_newGame = newGame;
		g_startPending = false;
		++g_loadGen;
		g_touched.clear();
		g_scanWanted = newGame;
		g_scanPending = false;
		g_offer.clear();
		g_msgOpen = false;
		g_menuWaitGen = 0;
		g_autoArmed = true;
		g_active = false;
		g_keyIdx = -1;
		g_recIdx = -1;
		if (g_run || !g_jobs.empty() || g_running) logger::info("game loading: dropping {} queued calls", g_jobs.size());
		g_run.reset();
		g_bgRun = false;
		g_jobs.clear();
		g_running = false;
		g_runningObj.reset();
		++g_jobGen;
		g_configs.clear();
		g_cur = -1;
	}

	namespace
	{
		// SkyUI's config manager announces itself with SKICP_configManagerReady after every game load; the configs
		// register in reaction to it. The restore starts once, a few seconds later, on the main thread.
		class ReadySink final : public RE::BSTEventSink<SKSE::ModCallbackEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const SKSE::ModCallbackEvent* ev, RE::BSTEventSource<SKSE::ModCallbackEvent>*) override
			{
				if (!ev || ev->eventName != "SKICP_configManagerReady") return RE::BSEventNotifyControl::kContinue;
				if (!g_autoArmed.exchange(false)) return RE::BSEventNotifyControl::kContinue;
				logger::info("config manager ready - restoring settings in 8 s");
				std::thread([] {
					std::this_thread::sleep_for(std::chrono::seconds(8));
						SKSE::GetTaskInterface()->AddTask([] { AfterLoadReady(); });
				}).detach();
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	namespace
	{
		class RaceMenuSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* ev, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				if (!ev || ev->opening || ev->menuName != "RaceSex Menu") return RE::BSEventNotifyControl::kContinue;
				if (g_scanPending.exchange(false)) {
					logger::info("character creation closed - looking for start buttons in 45 s");
					ScheduleScan(45);  // mods like Bathing in Skyrim register only after the character creation
				}
				if (!g_startPending.exchange(false)) return RE::BSEventNotifyControl::kContinue;
				logger::info("character creation closed - restore in 10 s");
				std::thread([] {
					std::this_thread::sleep_for(std::chrono::seconds(10));
					SKSE::GetTaskInterface()->AddTask([] { AfterCharacterCreation(); });
				}).detach();
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void InitEvents()
	{
		static ReadySink sink;
		SKSE::GetModCallbackEventSource()->AddEventSink(&sink);
		static RaceMenuSink race;
		if (auto ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(&race);
	}

	bool SessionActive() { return g_active || g_bgRun; }  // background runs need the mods' questions too (BiS start button)

	void OnUiCall(const UiCall& c)
	{
		std::scoped_lock l(g_lock);
		const auto& t = c.target;
		if (g_menuWatch)
			logger::info("  menu request: {} {} ({} strings){}", c.fn, t, c.sa.size(), c.caller && c.caller != static_cast<const void*>(Cur()) ? " from another script" : "");
		// Only the mod we drive counts. Other scripts (e.g. MCM Memory restoring SmoothCam at game start) also call
		// UI functions on the Journal Menu; their texts and questions must not land in our page or dialog.
		if (c.caller) {
			const void* mine = g_running && g_runningObj ? static_cast<const void*>(g_runningObj.get()) : static_cast<const void*>(Cur());
			if (mine && c.caller != mine) {
				static std::uint32_t told = 0;
				if (told++ < 20) logger::info("  ignored {} {} from another script", c.fn, t);
				return;
			}
		}
		if (g_running && g_runningObj && g_runningObj.get() != Cur()) {  // background run (restore/profile)
			if (c.fn == "InvokeStringA" && t == ".showMessageDialog" && g_run) OnRunMessage(c.sa.size() > 0 ? c.sa[0] : "");
			else if (c.fn == "InvokeStringA" && t == ".setMenuDialogOptions") g_menuOptions = c.sa;  // restore finds menu entries by text
			return;
		}
		if (c.fn == "SetInt" && t == ".optionCursorIndex") {
			g_cursor = c.i;
			} else if (c.fn == "SetFloat" && t == ".optionCursor.numValue") {
				g_btnEffect = true;
			if (g_cursor >= 0 && g_cursor < static_cast<int>(g_opts.size())) g_opts[g_cursor].num = c.f;
			g_sawValue = true;
			g_dirty = true;
			} else if (c.fn == "SetString" && t == ".optionCursor.strValue") {
				g_btnEffect = true;
			if (g_cursor >= 0 && g_cursor < static_cast<int>(g_opts.size())) g_opts[g_cursor].str = c.s;
			g_sawValue = true;
			g_dirty = true;
			} else if (c.fn == "InvokeIntA" && t == ".setOptionFlags") {
				g_btnEffect = true;
			if (c.ia.size() >= 2 && c.ia[0] >= 0 && c.ia[0] < static_cast<int>(g_opts.size())) g_opts[c.ia[0]].flags = c.ia[1];
			g_dirty = true;
			} else if (c.fn == "Invoke" && t == ".invalidateOptionData") {
				g_btnEffect = true;
			g_dirty = true;
			} else if (c.fn == "Invoke" && t == ".forcePageReset") {
				g_btnEffect = true;
			g_forceReset = true;
			++g_resetCount;
		} else if (c.fn == "InvokeString" && t == ".setInfoText") {
			g_info = c.s;
			std::string text = Display(g_info);
			for (size_t p; (p = text.find("\\n")) != std::string::npos;) text.replace(p, 2, "\n");  // SkyUI turns a written \n into a line break
			View::Js("mcm.info(" + Q(text) + ");");
		} else if (c.fn == "InvokeString" && t == ".setTitleText") {
			g_title = c.s;
		} else if (c.fn == "InvokeStringA" && t == ".setMenuDialogOptions") {
			g_menuOptions = c.sa;
		} else if (c.fn == "InvokeStringA" && t == ".showMessageDialog") {
				// the script now waits in a WaitMenuMode loop for SKICP_messageDialogClosed
				g_btnEffect = true;
				g_msgOpen = true;
			std::string msg = c.sa.size() > 0 ? c.sa[0] : "", ok = c.sa.size() > 1 ? c.sa[1] : "OK", cancel = c.sa.size() > 2 ? c.sa[2] : "";
			View::Js(std::format("mcm.message({},{},{});", QT(msg), QT(ok), QT(cancel)));
		} else {
			return;
		}
		// changes outside a running call (e.g. after a Wait in the mod's script)
		if (!g_running && g_jobs.empty() && (g_dirty || g_forceReset)) {
			AfterJob();
			// ForcePageReset after a Wait, a message box or from an event queues a SetPage; nothing else starts it
			// (only a finished job or the next click calls RunNext), so the page stayed as it was until the next click.
			// Started as a task: we are inside the mod's UI.Invoke here.
			if (!g_jobs.empty())
				SKSE::GetTaskInterface()->AddTask([] {
					std::scoped_lock l2(g_lock);
					RunNext();
				});
		}
	}

	namespace
	{
		// once: take over the hidden menus of Menu Maid 2 (Data\SKSE\Plugins\MenuMaid2.ini, [Visible] bName = false), so
		// they stay hidden when Menu Maid 2 is removed
		void ImportMenuMaidHidden()
		{
			if (std::filesystem::exists(Store::Dir() / "hidden.txt")) return;
			std::ifstream f("Data/SKSE/Plugins/MenuMaid2.ini");
			if (!f) f.open(Store::Dir() / "MenuMaid2.ini");  // copy kept for after Menu Maid 2 is removed
			std::string   l;
			bool          vis = false;
			std::set<std::string> off;
			while (std::getline(f, l)) {
				if (!l.empty() && l.back() == '\r') l.pop_back();
				if (l.rfind("\xEF\xBB\xBF", 0) == 0) l.erase(0, 3);
				if (!l.empty() && l[0] == '[') {
					vis = l == "[Visible]";
					continue;
				}
				auto eq = l.find('=');
				if (!vis || l.size() < 2 || l[0] != 'b' || eq == std::string::npos) continue;
				auto key = l.substr(1, eq - 1);
				auto val = l.substr(eq + 1);
				while (!key.empty() && key.back() == ' ') key.pop_back();
				if (val.find("false") != std::string::npos) off.insert(key);
			}
			int n = 0;
			for (auto& c : g_configs)
				if (off.contains(c.name)) {
					Store::SetHidden(c.script, c.name, true);
					++n;
				}
			if (n == 0) Store::SetHidden("", "", false);  // writes an empty hidden.txt: import done
			logger::info("Menu Maid 2: {} hidden menus taken over", n);
		}
	}

	void Open()
	{
		if (!View::Available()) {
			Notify("MCM Replacer: Prisma UI view not ready");
			return;
		}
		{
			std::scoped_lock l(g_lock);
			const auto t0 = Clock::now();
			Scan();
			ImportMenuMaidHidden();
			logger::info("scan took {:.1f} ms", std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
			g_cur = -1;  // a CloseConfig of the last session may still be queued; it carries its own object
			g_active = true;
			View::Js("mcm.mods(" + ModsJson() + ");");
			SendThemes();
		}
		View::Show();
		// reopen the mod that was open last time
		std::scoped_lock l(g_lock);
		// status line: a run still going, else the result of the last one (once), else empty
		if (g_run) Progress();
		else {
			View::Js(std::format("mcm.runInfo({},false);", Q(g_runNote)));
			g_runNote.clear();
		}
		ShowOffer();
		for (size_t i = 0; i < g_configs.size(); ++i)
			if (g_configs[i].name == g_lastMod) {
				View::Js(std::format("mcm.selectMod({});", i));
				SelectMod(static_cast<int>(i));
				break;
			}
	}

	void OnViewClosed()
	{
		std::scoped_lock l(g_lock);
		g_keyIdx = -1;
		if (Cur()) {
			std::erase_if(g_jobs, [](const Job& j) { return !j.always && j.fn != "CloseConfig"; });
			if (g_recIdx >= 0) RecordLive();
			auto close = Call("CloseConfig", {}, [] {
				if (!View::IsOpen()) g_active = false;
			});
			close.always = true;
			g_cur = -1;
			Enqueue(std::move(close));
			// g_active stays on until CloseConfig ran, so late UI calls of this config still land here
		} else {
			g_active = false;
		}
	}

	void KeyCaptured(std::int32_t code)
	{
		std::scoped_lock l(g_lock);
		const int idx = g_keyIdx;
		g_keyIdx = -1;
		if (idx < 0) return;
		g_recIdx = idx;
		Enqueue(Call("RemapKey", [idx, code] { return RE::MakeFunctionArguments(static_cast<std::int32_t>(idx), static_cast<std::int32_t>(code), RE::BSFixedString(""), RE::BSFixedString("")); }, Dirty));
	}

	void Action(const std::string& a)
	{
		auto p = Split(a, 4);
		const auto v = Lower(p[0]);  // Papyrus strings keep the case of an equal string seen earlier ("startScan")
		auto n = [&](size_t i) { return i < p.size() ? std::atoi(p[i].c_str()) : 0; };
		auto f = [&](size_t i) { return i < p.size() ? static_cast<float>(std::atof(p[i].c_str())) : 0.0f; };
		logger::info("action {}", a);

		if (v == "close") {
			View::Hide();
			OnViewClosed();
			return;
		}
		if (v == "mod") {
			SelectMod(n(1));
			return;
		}
		if (v == "msg") {
			// answer for ShowMessage(): must not wait in the queue, the running call is the one waiting for it
			if (n(1) == 0) g_btnCanceled = true;
			g_msgOpen = false;
			g_msgAnswered = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
			SKSE::ModCallbackEvent ev{ RE::BSFixedString("SKICP_messageDialogClosed"), RE::BSFixedString(""), static_cast<float>(n(1)), nullptr };
			SKSE::GetModCallbackEventSource()->SendEvent(&ev);
			return;
		}

		if (v == "forgetgone") {
			ForgetGone(n(1));
			return;
		}
		if (v == "proflist") {
			SendProfiles();
			return;
		}
		if (v == "profsave" || v == "profload" || v == "profdel") {
			const auto name = Store::CleanProfileName(p.size() > 1 ? (p.size() > 2 ? p[1] + "|" + p[2] : p[1]) : "");
			if (name.empty()) {
				View::Js("mcm.runInfo('Please enter a profile name.', true);");
				return;
			}
			if (v == "profsave") StartDump(name);
			else if (v == "profload") StartProfileLoad(name);
			else {
				std::error_code ec;
				std::filesystem::remove(Store::ProfilePath(name), ec);
				SendProfiles();
			}
			return;
		}
		if (v == "profstart") {  // start profile for new games; empty name = none
			Store::SetStartProfile(Store::CleanProfileName(p.size() > 1 ? (p.size() > 2 ? p[1] + "|" + p[2] : p[1]) : ""));
			SendProfiles();
			return;
		}
		if (v == "restorenow") {
			StartAutoRestore(true);
			return;
		}
		if (v == "startmode") {
			Store::SetStartMode(p.size() > 1 && !p[1].empty() ? p[1][0] : 'q');
			SendProfiles();
			return;
		}
		if (v == "textsize") {
			std::error_code ec;
			std::filesystem::create_directories(Store::Dir(), ec);
			std::ofstream f(Store::Dir() / "textsize.txt", std::ios::trunc);
			f << (p.size() > 1 ? p[1] : std::string("100")) << "\n";
			logger::info("text size: {}%", p.size() > 1 ? p[1] : "100");
			return;
		}
		if (v == "theme") {
			SetTheme(p.size() > 1 ? p[1] : std::string());
			return;
		}
		if (v == "lang") {  // this menu: AUTO, ENGLISH or a code
			const auto code = Lang::Norm(p.size() > 1 ? p[1] : std::string());
			Lang::WriteChoice(code);
			logger::info("language: {}", code);
			if (Lang::FwOn()) Lang::g_tf->SetLanguage(Lang::kMod, code.c_str());  // keeps F1 > Polyglot in step
			SendLangs();  // also when the framework's language did not change (own lang\*.js only)
			return;
		}
		if (v == "langall") {  // every mod that uses the Polyglot translation framework
			if (Lang::FwOn()) Lang::g_tf->SetLanguage(nullptr, Lang::Norm(p.size() > 1 ? p[1] : std::string()).c_str());
			SendLangs();
			return;
		}
		if (v == "startscan") {
			StartScan(true);
			return;
		}
		if (v == "startoffer") {  // answer to the offer: 1 = start them, 0 = not now, 2 = never ask for these mods
			std::scoped_lock l(g_lock);
			auto set = std::move(g_offer);
			g_offer.clear();
			if (n(1) == 1) StartPress(std::move(set), true);
			else if (n(1) == 2) {
				// start mode "do not start" (the mod's button on its page): no more offers, the user starts it when wanted
				for (auto& m : set) {
					Store::SetButtonMode(m.script, m.name, 'n');
					logger::info("start offer: {} - never ask again", Tr(m.name));
				}
			}
			return;
		}

		std::scoped_lock l(g_lock);
		if (!Cur()) return;
		const int idx = n(1);
		if (v == "hide") {
			auto& c = g_configs[g_cur];
			Store::SetHidden(c.script, c.name, n(1) != 0);
			View::Js(std::format("mcm.hidden({},{});", g_cur, Store::IsHidden(c.script, c.name) ? "true" : "false"));
			return;
		}
		if (v == "pin" || v == "pinmove" || v == "rename") {
			auto& c = g_configs[g_cur];
			if (v == "pin") Store::SetPinned(c.script, c.name, n(1) != 0);
			else if (v == "pinmove") Store::MovePinned(c.script, c.name, n(1));
			else Store::SetAlias(c.script, c.name, a.size() > 7 ? a.substr(7) : std::string());  // the whole rest: a name may hold '|'
			SendList();
			return;
		}
		if (v == "bmode") {
			auto& c = g_configs[g_cur];
			const char m = p.size() > 1 && !p[1].empty() ? p[1][0] : 'a';
			Store::SetButtonMode(c.script, c.name, m == 's' || m == 'n' ? m : 'a');
			BtnState(g_cur);
			return;
		}
		if (v == "excl" || v == "forget") {
			auto& c = g_configs[g_cur];
			if (v == "excl") Store::SetExcluded(c.script, c.name, n(1) != 0);
			else Store::Forget(c.script, c.name);
			View::Js(std::format("mcm.modState({},{},{});", g_cur, Store::SavedCount(c.script, c.name), Store::IsExcluded(c.script, c.name) ? "true" : "false"));
			return;
		}
		if (v == "page") {
			const int pi = n(1);
			std::string name = pi >= 0 && pi < static_cast<int>(g_pages.size()) ? g_pages[pi] : "";
			g_page = name;
			g_pageIdx = pi;
			g_info.clear();
			g_resetCursor = true;
			{
				// paging through quickly: only the page chosen last is built (SmoothCam pages take 1-2 s each)
				std::erase_if(g_jobs, [](const Job& j) { return !j.watch && (j.fn == "SetPage" || j.fn == "HighlightOption"); });
			}
			Enqueue(Call("SetPage", [name, pi] { return RE::MakeFunctionArguments(RE::BSFixedString(name), static_cast<std::int32_t>(pi)); }, [pi] {
				if (pi == g_pageIdx) ReadPage();  // a page passed over meanwhile is not shown
			}));
		} else if (v == "hl") {
			Enqueue(Call("HighlightOption", [idx] { return IntArg(idx); }));
		} else if (v == "sel") {
			const bool isBtn = idx >= 0 && idx < static_cast<int>(g_opts.size()) && (g_opts[idx].type == kText || PresetToggle(g_opts, idx, g_page));
			if (isBtn) {
				// a button: remember it if it did something (start/enable, load preset), see OnButtonDone
				const auto&  o = g_opts[idx];
				Store::Entry e{ g_page, o.text, Occurrence(g_opts, idx), kText, 0.0f, o.str, o.type == kToggle ? static_cast<int>(kToggle) : -1 };
				const int    cur = g_cur;
				g_btnEffect = false;
				g_btnCanceled = false;
				Enqueue(Call("SelectOption", [idx] { return IntArg(idx); }, [e, cur] {
					Dirty();
					OnButtonDone(e, cur);
				}));
			} else {
				g_recIdx = idx;
				Enqueue(Call("SelectOption", [idx] { return IntArg(idx); }, Dirty));
			}
		} else if (v == "def") {
			g_recIdx = idx;
			Enqueue(Call("ResetOption", [idx] { return IntArg(idx); }, Dirty));
		} else if (v == "slider") {
			Enqueue(Call("RequestSliderDialogData", [idx] { return IntArg(idx); }, [idx] {
				auto p = Floats(Var(Cur(), "_sliderParams"));
				p.resize(5, 0.0f);
				auto fmt = idx >= 0 && idx < static_cast<int>(g_opts.size()) ? g_opts[idx].str : "";
				View::Js(std::format("mcm.slider({},{},{},{},{},{},{});", idx, Num(p[0]), Num(p[1]), Num(p[2]), Num(p[3]), Num(p[4]), Q(fmt)));
			}));
		} else if (v == "sliderok") {
			const float val = f(2);
			g_recIdx = idx;
			Enqueue(Call("SetSliderValue", [val] { return RE::MakeFunctionArguments(static_cast<float>(val)); }, Dirty));
		} else if (v == "menu") {
			g_menuOptions.clear();
			const int resets = g_resetCount;
			g_menuWatch = true;
			Enqueue(Call("RequestMenuDialogData", [idx] { return IntArg(idx); }, [idx, resets] {
				g_menuWatch = false;
				auto p = Ints(Var(Cur(), "_menuParams"));
				p.resize(2, -1);
				// some mods use a menu option as a switch: on the click they change a mode and reset the page, without
				// any menu entries. SkyUI then simply shows the new page; an empty list would only show "Cancel"
				const bool reset = g_resetCount != resets;
				// SKI_ConfigBase patched by MCM Recorder may skip UI.InvokeStringA, but keeps the list in this property
				if (g_menuOptions.empty() && !reset && Cur())
					if (auto prop = Cur()->GetProperty("MostRecentlyConfiguredMenuDialogOptions")) g_menuOptions = Strings(prop);
				if (g_menuOptions.empty() && !reset && g_cur >= 0 && g_cur < static_cast<int>(g_configs.size()) && g_configs[g_cur].helper) {
					g_menuOptions = HelperMenuEntries(g_configs[g_cur].obj.get(), g_configs[g_cur].name, g_page, g_opts, idx);
					if (!g_menuOptions.empty()) logger::info("menu {}: {} entries from MCM Helper's config.json", idx, g_menuOptions.size());
				}
				if (g_menuOptions.empty()) {
					logger::info("menu {}: no entries{}, no dialog", idx, reset ? " (the mod reset its page)" : "");
					Dirty();
					return;
				}
				std::string list = "[";
				for (size_t i = 0; i < g_menuOptions.size(); ++i) list += (i ? "," : "") + QT(g_menuOptions[i]);
				list += "]";
				View::Js(std::format("mcm.menu({},{},{},{});", idx, list, p[0], p[1]));
			}));
		} else if (v == "menuok") {
			const int sel = n(2);
			g_recIdx = idx;
			g_recMenu = sel;
			Enqueue(Call("SetMenuIndex", [sel] { return IntArg(sel); }, Dirty));
		} else if (v == "input") {
			Enqueue(Call("RequestInputDialogData", [idx] { return IntArg(idx); }, [idx] {
				View::Js(std::format("mcm.input({},{});", idx, QT(String(Var(Cur(), "_inputStartText")))));
			}));
		} else if (v == "inputok") {
			std::string text = p.size() > 2 ? p[2] : "";
			if (p.size() > 3) text += "|" + p[3];
			g_recIdx = idx;
			Enqueue(Call("SetInputText", [text] { return RE::MakeFunctionArguments(RE::BSFixedString(text)); }, Dirty));
		} else if (v == "color") {
			Enqueue(Call("RequestColorDialogData", [idx] { return IntArg(idx); }, [idx] {
				auto p = Ints(Var(Cur(), "_colorParams"));
				p.resize(2, -1);
				View::Js(std::format("mcm.color({},{},{});", idx, p[0], p[1]));
			}));
		} else if (v == "colorok") {
			const int col = n(2);
			g_recIdx = idx;
			Enqueue(Call("SetColorValue", [col] { return IntArg(col); }, Dirty));
		} else if (v == "key") {
			g_keyIdx = idx;
			View::CaptureKey(true);
		} else if (v == "keycancel") {
			g_keyIdx = -1;
			View::CaptureKey(false);
		} else if (v == "keyset") {
			// Magelight UI gives the keyboard to the page, not to the game's input: the page sends the key it caught
			View::CaptureKey(false);
			KeyCaptured(n(1));  // g_lock is recursive
		} else if (v == "unmap") {
			g_recIdx = idx;
			Enqueue(Call("RemapKey", [idx] { return RE::MakeFunctionArguments(static_cast<std::int32_t>(idx), static_cast<std::int32_t>(-1), RE::BSFixedString(""), RE::BSFixedString("")); }, Dirty));
		} else if (v == "cancel") {
			// dialog canceled: SkyUI only resets _activeOption on the next request, nothing to call
		}
	}

	void TestAction(const std::string& a)
	{
		if (a.rfind("modname|", 0) == 0) {
			const auto name = a.substr(8);
			std::scoped_lock l(g_lock);
			for (size_t i = 0; i < g_configs.size(); ++i)
				if (_stricmp(g_configs[i].name.c_str(), name.c_str()) == 0 || _stricmp(Tr(g_configs[i].name).c_str(), name.c_str()) == 0) {
					View::Js(std::format("mcm.selectMod({});", i));
					SelectMod(static_cast<int>(i));
					return;
				}
			logger::warn("test: no mod named {}", name);
			return;
		}
		if (a.rfind("pad|", 0) == 0) {  // controller button as the view gets it
			View::Js(std::format("mcm.pad({});", Q(a.substr(4))));
			return;
		}
		if (a == "list") {
			std::scoped_lock l(g_lock);
			for (auto& c : g_configs) logger::info("  mod: {} | {} | {}{}", c.name, Tr(c.name), c.script, c.helper ? " (MCM Helper)" : "");
			return;
		}
		if (a == "dump") {  // the page as read: pages, title and every option that is not empty
			std::scoped_lock l(g_lock);
			logger::info("  dump: page '{}' #{} of {} pages, title '{}'", g_page, g_pageIdx, g_pages.size(), g_title);
			for (auto& p : g_pages) logger::info("    page: '{}'", p);
			for (size_t i = 0; i < g_opts.size(); ++i)
				if (g_opts[i].type != kEmpty) logger::info("    opt {}: type {} flags {} '{}' str '{}' num {}", i, g_opts[i].type, g_opts[i].flags, g_opts[i].text, g_opts[i].str, g_opts[i].num);
			return;
		}
		Action(a);
	}
}
