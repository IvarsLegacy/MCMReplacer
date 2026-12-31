#include "store.h"

namespace MCME::Store
{
	namespace
	{
		std::mutex            g_lock;
		bool                  g_loaded = false;
		Set                   g_auto;
		std::set<std::string> g_excl;
		std::map<std::string, char> g_bmode;
		std::set<std::string> g_hidden;
		std::vector<std::string>           g_pinned;
		std::map<std::string, std::string> g_alias;
		std::string           g_start;
		char                  g_startMode = 'q';
		// new-game values: script|name -> page -> option (text, occ, type) -> entry
		using PageVals = std::map<std::tuple<std::string, int, int>, Entry>;
		std::map<std::string, std::map<std::string, PageVals>> g_fresh;
		bool                  g_freshLoaded = false, g_freshDirty = false;

		void EnsureFresh()
		{
			if (g_freshLoaded) return;
			g_freshLoaded = true;
			Set s;
			Load(Dir() / "defaults.tsv", s);
			for (auto& m : s)
				for (auto& e : m.entries) g_fresh[Key(m.script, m.name)][e.page][{ e.text, e.occ, e.type }] = e;
		}

		bool SameValue(const Entry& a, const Entry& b)
		{
			if (a.type == 5 || a.type == 8) return a.str == b.str;  // menu, input: the shown text
			return std::fabs(a.num - b.num) < 0.0001f;
		}

		std::string Esc(const std::string& s)
		{
			std::string o;
			for (char c : s) {
				if (c == '\\') o += "\\\\";
				else if (c == '\t') o += "\\t";
				else if (c == '\n') o += "\\n";
				else if (c == '\r') o += "\\r";
				else o += c;
			}
			return o;
		}
		std::string Unesc(const std::string& s)
		{
			std::string o;
			for (size_t i = 0; i < s.size(); ++i) {
				if (s[i] == '\\' && i + 1 < s.size()) {
					const char n = s[++i];
					o += n == 't' ? '\t' : n == 'n' ? '\n' : n == 'r' ? '\r' : n;
				} else o += s[i];
			}
			return o;
		}
		std::vector<std::string> Cols(const std::string& line)
		{
			std::vector<std::string> c;
			size_t s = 0;
			for (;;) {
				auto p = line.find('\t', s);
				c.push_back(Unesc(line.substr(s, p == std::string::npos ? std::string::npos : p - s)));
				if (p == std::string::npos) break;
				s = p + 1;
			}
			return c;
		}

		void EnsureLoaded()
		{
			if (g_loaded) return;
			g_loaded = true;
			Load(Dir() / "auto.tsv", g_auto);
			std::ifstream f(Dir() / "exclude.txt");
			std::string   l;
			while (std::getline(f, l)) {
				if (!l.empty() && l.back() == '\r') l.pop_back();
				if (!l.empty()) g_excl.insert(l);
			}
			std::ifstream b(Dir() / "buttons.txt");
			while (std::getline(b, l)) {
				if (!l.empty() && l.back() == '\r') l.pop_back();
				auto t = l.rfind('\t');
				if (t != std::string::npos && t + 1 < l.size()) g_bmode[l.substr(0, t)] = l[t + 1];
			}
			std::ifstream hf(Dir() / "hidden.txt");
			while (std::getline(hf, l)) {
				if (!l.empty() && l.back() == '\r') l.pop_back();
				if (!l.empty()) g_hidden.insert(l);
			}
			std::ifstream pf(Dir() / "pinned.txt");
			while (std::getline(pf, l)) {
				if (!l.empty() && l.back() == '\r') l.pop_back();
				if (!l.empty() && std::find(g_pinned.begin(), g_pinned.end(), l) == g_pinned.end()) g_pinned.push_back(l);
			}
			std::ifstream nf(Dir() / "names.txt");
			while (std::getline(nf, l)) {
				if (!l.empty() && l.back() == '\r') l.pop_back();
				auto t = l.rfind('\t');
				if (t != std::string::npos && t > 0 && t + 1 < l.size()) g_alias[l.substr(0, t)] = l.substr(t + 1);
			}
			std::ifstream sp(Dir() / "startprofile.txt");
			if (std::getline(sp, g_start) && !g_start.empty() && g_start.back() == '\r') g_start.pop_back();
			std::ifstream sm(Dir() / "startbuttons.txt");
			if (std::getline(sm, l) && !l.empty() && (l[0] == 'o' || l[0] == 'q' || l[0] == 'a')) g_startMode = l[0];
			logger::info("store: {} mods with saved settings, {} excluded, start profile '{}'", g_auto.size(), g_excl.size(), g_start);
		}

		void SaveExcl()
		{
			std::error_code ec;
			std::filesystem::create_directories(Dir(), ec);
			std::ofstream f(Dir() / "exclude.txt", std::ios::trunc);
			for (auto& k : g_excl) f << k << "\n";
		}

		void SaveBmode()
		{
			std::error_code ec;
			std::filesystem::create_directories(Dir(), ec);
			std::ofstream f(Dir() / "buttons.txt", std::ios::trunc);
			for (auto& [k, v] : g_bmode) f << k << "\t" << v << "\n";
		}

		bool SameOption(const Entry& a, const Entry& b) { return a.page == b.page && a.text == b.text && a.occ == b.occ && a.type == b.type; }
	}

	std::string Key(const std::string& script, const std::string& name) { return script + "|" + name; }

	namespace
	{
		// Data\SKSE\Plugins\MCMReplacer.ini "SaveLocation = data": keep the settings in Data\SKSE\MCMReplacer, so Mod
		// Organizer 2 catches them in Overwrite (one set per MO2 profile). Default: documents.
		bool UseDataFolder()
		{
			std::ifstream f("Data/SKSE/Plugins/MCMReplacer.ini");
			std::string   l;
			bool          r = false;
			while (std::getline(f, l)) {
				std::string k;
				for (char ch : l)
					if (!std::isspace(static_cast<unsigned char>(ch))) k += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
				if (k.rfind("savelocation=", 0) == 0) r = k.substr(13) == "data";
			}
			return r;
		}
	}

	std::filesystem::path Dir()
	{
		static std::filesystem::path d = [] {
			auto p = SKSE::log::log_directory();
			if (UseDataFolder()) {
				const std::filesystem::path dir = "Data/SKSE/MCMReplacer";
				std::error_code             ec;
				// first start with SaveLocation = data: copy the settings from Documents (copy, so switching back keeps them)
				if (p && !std::filesystem::exists(dir, ec) && std::filesystem::is_directory(*p / "MCMReplacer", ec)) {
					std::filesystem::create_directories(dir, ec);
					std::filesystem::copy(*p / "MCMReplacer", dir, std::filesystem::copy_options::recursive, ec);
					if (ec) logger::error("could not copy the settings to {}: {}", dir.string(), ec.message());
					else logger::info("settings copied from {} to {}", (*p / "MCMReplacer").string(), dir.string());
				}
				logger::info("settings folder: {} (SaveLocation = data)", dir.string());
				return dir;
			}
			if (!p) return std::filesystem::path("MCMReplacer");
			const auto dir = *p / "MCMReplacer";
			// the private build before 1.0.0 was called MCMErsatz: move its settings over once
			const auto old = *p / "MCMErsatz";
			std::error_code ec;
			if (!std::filesystem::exists(dir, ec) && std::filesystem::is_directory(old, ec)) {
				std::filesystem::rename(old, dir, ec);
				if (ec) logger::error("could not move {} to {}: {}", old.string(), dir.string(), ec.message());
				else logger::info("settings moved from {} to {}", old.string(), dir.string());
			}
			return dir;
		}();
		return d;
	}

	bool Load(const std::filesystem::path& p, Set& out)
	{
		out.clear();
		std::ifstream f(p, std::ios::binary);
		if (!f) return false;
		std::string l;
		while (std::getline(f, l)) {
			if (!l.empty() && l.back() == '\r') l.pop_back();
			if (l.empty() || l[0] == '#') continue;
			auto c = Cols(l);
			if (c[0] == "M" && c.size() >= 3) {
				out.push_back({ c[1], c[2], {} });
			} else if (c[0] == "E" && c.size() >= 8 && !out.empty()) {
				Entry e;
				e.page = c[1];
				e.text = c[2];
				e.occ = std::atoi(c[3].c_str());
				e.type = std::atoi(c[4].c_str());
				e.num = static_cast<float>(std::atof(c[5].c_str()));
				e.str = c[6];
				e.menuIdx = std::atoi(c[7].c_str());
				out.back().entries.push_back(std::move(e));
			}
		}
		return true;
	}

	bool Save(const std::filesystem::path& p, const Set& s)
	{
		std::error_code ec;
		std::filesystem::create_directories(p.parent_path(), ec);
		auto tmp = p;
		tmp += ".tmp";
		{
			std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
			if (!f) return false;
			f << "# MCM Replacer settings. M script name / E page text occurrence type num str menuIndex\n";
			for (auto& m : s) {
				f << "M\t" << Esc(m.script) << "\t" << Esc(m.name) << "\n";
				for (auto& e : m.entries)
					f << "E\t" << Esc(e.page) << "\t" << Esc(e.text) << "\t" << e.occ << "\t" << e.type << "\t" << std::format("{}", e.num) << "\t" << Esc(e.str) << "\t" << e.menuIdx << "\n";
			}
			if (!f) return false;
		}
		std::filesystem::rename(tmp, p, ec);
		return !ec;
	}

	Set AutoCopy()
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		return g_auto;
	}

	void Record(const std::string& script, const std::string& name, const Entry& e, bool dropEarlierValues)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		auto it = std::find_if(g_auto.begin(), g_auto.end(), [&](const Mod& m) { return m.script == script && m.name == name; });
		if (it == g_auto.end()) {
			g_auto.push_back({ script, name, {} });
			it = std::prev(g_auto.end());
		}
		std::erase_if(it->entries, [&](const Entry& x) { return SameOption(x, e); });
		// loading a preset sets the values itself: values changed before it would overwrite the preset when restored
		if (dropEarlierValues) std::erase_if(it->entries, [](const Entry& x) { return x.type != 2; });
		it->entries.push_back(e);  // latest change last: restored in the order the user made them
		if (!Save(Dir() / "auto.tsv", g_auto)) logger::error("store: could not write auto.tsv");
		logger::info("saved {} / {} / {} = {} {}", name, e.page, e.text, e.num, e.str);
	}

	void Forget(const std::string& script, const std::string& name)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		std::erase_if(g_auto, [&](const Mod& m) { return m.script == script && m.name == name; });
		Save(Dir() / "auto.tsv", g_auto);
	}

	int SavedCount(const std::string& script, const std::string& name)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		for (auto& m : g_auto)
			if (m.script == script && m.name == name) return static_cast<int>(m.entries.size());
		return 0;
	}

	bool IsExcluded(const std::string& script, const std::string& name)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		return g_excl.contains(Key(script, name));
	}

	void SetExcluded(const std::string& script, const std::string& name, bool on)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		if (on) g_excl.insert(Key(script, name));
		else g_excl.erase(Key(script, name));
		SaveExcl();
	}

	bool IsHidden(const std::string& script, const std::string& name)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		return g_hidden.contains(Key(script, name));
	}

	void SetHidden(const std::string& script, const std::string& name, bool on)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		if (on) g_hidden.insert(Key(script, name));
		else g_hidden.erase(Key(script, name));
		std::error_code ec;
		std::filesystem::create_directories(Dir(), ec);
		std::ofstream f(Dir() / "hidden.txt", std::ios::trunc);
		for (auto& k : g_hidden) f << k << "\n";
	}

	namespace
	{
		void SaveList()
		{
			std::error_code ec;
			std::filesystem::create_directories(Dir(), ec);
			std::ofstream p(Dir() / "pinned.txt", std::ios::trunc);
			for (auto& k : g_pinned) p << k << "\n";
			std::ofstream n(Dir() / "names.txt", std::ios::trunc);
			for (auto& [k, v] : g_alias) n << k << '\t' << v << "\n";
		}
	}

	int PinIndex(const std::string& script, const std::string& name)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		auto it = std::find(g_pinned.begin(), g_pinned.end(), Key(script, name));
		return it == g_pinned.end() ? -1 : static_cast<int>(it - g_pinned.begin());
	}

	void SetPinned(const std::string& script, const std::string& name, bool on)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		const auto k = Key(script, name);
		std::erase(g_pinned, k);
		if (on) g_pinned.push_back(k);
		SaveList();
	}

	void MovePinned(const std::string& script, const std::string& name, int by)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		auto it = std::find(g_pinned.begin(), g_pinned.end(), Key(script, name));
		if (it == g_pinned.end()) return;
		const auto i = it - g_pinned.begin(), j = std::clamp<std::ptrdiff_t>(i + by, 0, static_cast<std::ptrdiff_t>(g_pinned.size()) - 1);
		if (i == j) return;
		auto k = *it;
		g_pinned.erase(it);
		g_pinned.insert(g_pinned.begin() + j, k);
		SaveList();
	}

	std::string Alias(const std::string& script, const std::string& name)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		auto it = g_alias.find(Key(script, name));
		return it == g_alias.end() ? std::string() : it->second;
	}

	void SetAlias(const std::string& script, const std::string& name, const std::string& alias)
	{
		std::string a;
		for (unsigned char ch : alias) if (ch >= 0x20) a += static_cast<char>(ch);  // no tabs or line breaks in the file
		while (!a.empty() && a.back() == ' ') a.pop_back();
		while (!a.empty() && a.front() == ' ') a.erase(a.begin());
		if (a.size() > 80) a.resize(80);
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		if (a.empty()) g_alias.erase(Key(script, name));
		else g_alias[Key(script, name)] = a;
		SaveList();
	}

	char ButtonMode(const std::string& script, const std::string& name)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		auto it = g_bmode.find(Key(script, name));
		return it == g_bmode.end() ? 'a' : it->second;
	}

	void SetButtonMode(const std::string& script, const std::string& name, char mode)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		if (mode == 'a') g_bmode.erase(Key(script, name));
		else g_bmode[Key(script, name)] = mode;
		SaveBmode();
	}

	std::vector<Entry> Buttons(const std::string& script, const std::string& name)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		std::vector<Entry> out;
		for (auto& m : g_auto)
			if (m.script == script && m.name == name)
				for (auto& e : m.entries)
					if (e.type == 2) out.push_back(e);
		return out;
	}

	int ButtonCount(const std::string& script, const std::string& name) { return static_cast<int>(Buttons(script, name).size()); }

	std::string StartProfile()
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		return g_start;
	}

	void SetStartProfile(const std::string& name)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		g_start = name;
		std::error_code ec;
		std::filesystem::create_directories(Dir(), ec);
		std::ofstream f(Dir() / "startprofile.txt", std::ios::trunc);
		f << name << "\n";
	}

	char StartMode()
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		return g_startMode;
	}

	void SetStartMode(char mode)
	{
		std::scoped_lock l(g_lock);
		EnsureLoaded();
		g_startMode = mode == 'o' || mode == 'a' ? mode : 'q';
		std::error_code ec;
		std::filesystem::create_directories(Dir(), ec);
		std::ofstream f(Dir() / "startbuttons.txt", std::ios::trunc);
		f << g_startMode << "\n";
	}

	bool IsNewGameValue(const std::string& script, const std::string& name, const Entry& e, bool& known)
	{
		std::scoped_lock l(g_lock);
		EnsureFresh();
		known = false;
		auto m = g_fresh.find(Key(script, name));
		if (m == g_fresh.end()) return false;
		auto p = m->second.find(e.page);
		if (p == m->second.end()) return false;
		auto o = p->second.find({ e.text, e.occ, e.type });
		if (o == p->second.end()) return false;
		known = true;
		return SameValue(o->second, e);
	}

	void LearnNewGamePage(const std::string& script, const std::string& name, const std::string& page, const std::vector<Entry>& values)
	{
		std::scoped_lock l(g_lock);
		EnsureFresh();
		PageVals pv;
		for (auto& e : values) pv[{ e.text, e.occ, e.type }] = e;
		auto& slot = g_fresh[Key(script, name)][page];
		if (slot.size() == pv.size() && std::equal(slot.begin(), slot.end(), pv.begin(), [](auto& a, auto& b) { return a.first == b.first && SameValue(a.second, b.second); }))
			return;
		slot = std::move(pv);
		g_freshDirty = true;
	}

	namespace
	{
		std::set<std::string> g_noStart;
		bool                  g_noStartLoaded = false;
		void                  EnsureNoStart()
		{
			if (g_noStartLoaded) return;
			g_noStartLoaded = true;
			std::ifstream f(Dir() / "nostart.txt");
			std::string   l;
			while (std::getline(f, l)) {
				if (!l.empty() && l.back() == '\r') l.pop_back();
				if (!l.empty()) g_noStart.insert(l);
			}
		}
	}

	bool NoStartKnown(const std::string& script, const std::string& name)
	{
		std::scoped_lock l(g_lock);
		EnsureNoStart();
		return g_noStart.contains(Key(script, name));
	}

	void SetNoStart(const std::vector<std::string>& keys, const std::vector<std::string>& waiting)
	{
		std::scoped_lock l(g_lock);
		EnsureNoStart();
		for (auto& k : keys) g_noStart.insert(k);
		for (auto& k : waiting) g_noStart.erase(k);
		std::error_code ec;
		std::filesystem::create_directories(Dir(), ec);
		std::ofstream f(Dir() / "nostart.txt", std::ios::trunc);
		for (auto& k : g_noStart) f << k << "\n";
	}

	void SaveNewGameValues()
	{
		std::scoped_lock l(g_lock);
		if (!g_freshDirty) return;
		g_freshDirty = false;
		Set s;
		for (auto& [k, pages] : g_fresh) {
			const auto bar = k.find('|');
			Mod m{ k.substr(0, bar), bar == std::string::npos ? std::string() : k.substr(bar + 1), {} };
			for (auto& [page, vals] : pages)
				for (auto& [id, e] : vals) m.entries.push_back(e);
			s.push_back(std::move(m));
		}
		if (!Save(Dir() / "defaults.tsv", s)) logger::error("store: could not write defaults.tsv");
	}

	std::string CleanProfileName(std::string name)
	{
		std::string o;
		for (char c : name)
			if (!std::strchr("\\/:*?\"<>|\t\r\n", c)) o += c;
		while (!o.empty() && (o.back() == ' ' || o.back() == '.')) o.pop_back();
		while (!o.empty() && o.front() == ' ') o.erase(o.begin());
		if (o.size() > 60) o.resize(60);
		return o;
	}

	std::filesystem::path ProfilePath(const std::string& name)
	{
		auto w = SKSE::stl::utf8_to_utf16(name);
		return Dir() / "profiles" / (std::filesystem::path(w ? *w : L"Profile") += L".tsv");
	}

	std::vector<std::string> Profiles()
	{
		std::vector<std::string> out;
		std::error_code          ec;
		for (auto& e : std::filesystem::directory_iterator(Dir() / "profiles", ec)) {
			if (!e.is_regular_file() || e.path().extension() != L".tsv") continue;
			auto s = SKSE::stl::utf16_to_utf8(e.path().stem().wstring());
			if (s) out.push_back(*s);
		}
		std::sort(out.begin(), out.end());
		return out;
	}
}
