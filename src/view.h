#pragma once
// Prisma UI view "MCMReplacer/index.html" and the input that belongs to it.

namespace MCME::View
{
	void Init();                      // kDataLoaded
	bool Available();
	bool IsOpen();
	bool ShiftHeld();                 // a Shift key is held right now (game input events)
	void Show();                      // main thread
	void Hide();                      // main thread
	void Js(const std::string& js);   // any thread; runs on the main thread
	void CaptureKey(bool on);         // next key press goes to MCM::KeyCaptured
	// another DLL draws the menu instead of the page (SKSE Menu Framework bridge): Js() goes to its sink, no host is shown
	using BridgeSink = void (*)(const char* js);
	void SetBridge(BridgeSink sink);  // main thread; nullptr = back to Prisma / Magelight
	bool Bridged();
}
