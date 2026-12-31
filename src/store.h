#pragma once
// Saved MCM settings. Files live next to the SKSE logs (My Games\Skyrim Special Edition\SKSE\MCMReplacer\), not in Data
// (unless MCMReplacer.ini says SaveLocation = data: then Data\SKSE\MCMReplacer, for Mod Organizer 2 Overwrite),
// so they survive mod reinstalls and do not belong to any save game:
//   auto.tsv        every option the user changed in this menu (restored automatically after loading a game)
//   exclude.txt     mods that must not be restored automatically (one key per line)
//   profiles\*.tsv  "save all" snapshots of every MCM
// An option is identified by mod (script + ModName), page name, option text and the n-th occurrence of that text.

namespace MCME::Store
{
	// type 2 (text option) = a button the user pressed (start/enable, load preset). Restored first, in the order pressed.
	struct Entry
	{
		std::string page;
		std::string text;
		int         occ = 0;    // n-th option with this type and text on the page
		int         type = 0;   // SKI option type (3 toggle ... 8 input)
		float       num = 0.0f;
		std::string str;
		int         menuIdx = -1;  // menus: index to pass to SetMenuIndex
	};

	struct Mod
	{
		std::string        script;
		std::string        name;  // ModName as the script has it (may be a $KEY)
		std::vector<Entry> entries;
	};

	using Set = std::vector<Mod>;

	std::string Key(const std::string& script, const std::string& name);

	std::filesystem::path Dir();
	bool                  Load(const std::filesystem::path& p, Set& out);
	bool                  Save(const std::filesystem::path& p, const Set& s);

	// automatic set (main thread or VM thread, internally locked)
	Set  AutoCopy();
	void Record(const std::string& script, const std::string& name, const Entry& e, bool dropEarlierValues = false);
	void Forget(const std::string& script, const std::string& name);
	int  SavedCount(const std::string& script, const std::string& name);

	// mods hidden from the list (Menu Maid 2's "visibility" page, without Menu Maid)
	bool IsHidden(const std::string& script, const std::string& name);
	void SetHidden(const std::string& script, const std::string& name, bool on);

	// the user's own list: mods pinned to the top (in this order, pinned.txt) and own names (names.txt)
	int         PinIndex(const std::string& script, const std::string& name);  // -1 = not pinned
	void        SetPinned(const std::string& script, const std::string& name, bool on);
	void        MovePinned(const std::string& script, const std::string& name, int by);
	std::string Alias(const std::string& script, const std::string& name);  // "" = the mod's own name
	void        SetAlias(const std::string& script, const std::string& name, const std::string& alias);

	bool IsExcluded(const std::string& script, const std::string& name);
	void SetExcluded(const std::string& script, const std::string& name, bool on);

	// buttons: 'a' press automatically (default), 's' user starts the mod himself (listed), 'n' never
	char ButtonMode(const std::string& script, const std::string& name);
	// mods a start scan of a new game found not waiting for a start (nostart.txt): later new games do not open them again
	bool NoStartKnown(const std::string& script, const std::string& name);
	void SetNoStart(const std::vector<std::string>& keys, const std::vector<std::string>& waiting);
	void SetButtonMode(const std::string& script, const std::string& name, char mode);
	int  ButtonCount(const std::string& script, const std::string& name);
	std::vector<Entry> Buttons(const std::string& script, const std::string& name);

	// profile applied automatically in a new game (empty = none)
	std::string StartProfile();
	void        SetStartProfile(const std::string& name);

	// start buttons of mods not started yet (new game): 'o' off, 'q' ask once (default), 'a' press automatically
	char StartMode();
	void SetStartMode(char mode);

	// How every page looks in a fresh new game (defaults.tsv), learned whenever a page is read there before anything on
	// it was changed. A profile or the automatic set skips a page in a new game when all its saved values are these.
	// known = the option was seen in a new game; returns true when the saved value is the new-game value.
	bool IsNewGameValue(const std::string& script, const std::string& name, const Entry& e, bool& known);
	void LearnNewGamePage(const std::string& script, const std::string& name, const std::string& page, const std::vector<Entry>& values);
	void SaveNewGameValues();  // once a run is finished

	std::vector<std::string> Profiles();
	std::filesystem::path    ProfilePath(const std::string& name);
	std::string              CleanProfileName(std::string name);
}
