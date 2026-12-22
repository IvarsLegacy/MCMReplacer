#pragma once
// Pause menu "Mod Configuration": SkyUI's journal calls _root.QuestJournalFader.Menu_mc.ConfigPanelOpen() to show its
// MCM panel. When the journal opens, that member is replaced by a native function that closes the journal and opens
// MCM Replacer instead (Shift held: SkyUI's own panel). Nothing on disk is changed; without this DLL SkyUI's own panel opens as before.

namespace MCME::Journal
{
	void Init();  // kDataLoaded
}
