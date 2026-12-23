// Watches SKSE's Papyrus "UI.*" natives. The native function objects stay exactly as they are; only the Call slot of
// their vtables is pointed at Observe-then-forward. Every call reaches the original unchanged (SkyUI and every other UI
// user behave as before); only while the MCM Replacer view is open are calls aimed at the SkyUI config panel copied to
// MCM::OnUiCall first. Other natives that share a vtable pass straight through. No polling, no script replacement.
#include "hook.h"
#include "mcm.h"
#undef GetObject  // Windows macro (GetObjectA) would hide Variable::GetObject

namespace MCME::Hook
{
	namespace
	{
		using namespace RE::BSScript;
		using RE::BSTSmartPointer;
		using Call_t = IFunction::CallResult (*)(IFunction*, const BSTSmartPointer<Stack>&, ErrorLogger*, RE::BSScript::Internal::VirtualMachine*, bool);

		constexpr std::size_t      kCallSlot = 0x0F;
		constexpr std::string_view kRoot = "_root.ConfigPanelFader.configPanel";

		// built once in Install() before the vtables are patched, read-only afterwards
		std::vector<std::pair<void**, Call_t>>    g_vtables;  // vtable -> original Call
		std::vector<std::pair<IFunction*, std::string>> g_watched;  // function object -> name
		Call_t                                    g_origCall = nullptr;
		IFunction*                                g_setMenuOptions = nullptr;  // MCM Helper's MCM_ConfigBase.SetMenuOptions
		std::atomic<void**>                       g_helperVtbl{ nullptr };     // its vtable (in MCMHelper.dll) ...
		std::atomic<Call_t>                       g_helperOrig{ nullptr };     // ... and its original Call

		// SetMenuOptions(string a_ID, string[] a_options, string[] a_shortNames): copy id and entries, always (mods call it
		// in OnConfigInit/OnConfigOpen/OnPageSelect, also before our menu was opened)
		std::vector<std::string> StrArray(const Variable& v);
		void ObserveSetMenuOptions(IFunction* self, Stack* stack)
		{
			auto frame = stack->top;
			if (!frame || frame->owningFunction.get() != self || self->GetParamCount() < 2) return;
			const auto page = stack->GetPageForFrame(frame);
			auto& vId = stack->GetStackFrameVariable(frame, 0, page);
			auto& vOpts = stack->GetStackFrameVariable(frame, 1, page);
			if (!vId.IsString()) return;
			const void* obj = frame->self.IsObject() ? static_cast<const void*>(frame->self.GetObject().get()) : nullptr;
			MCM::OnHelperMenuOptions(obj, std::string(vId.GetString()), StrArray(vOpts));
		}

		bool IEquals(std::string_view a, std::string_view b)
		{
			return a.size() == b.size() && _strnicmp(a.data(), b.data(), a.size()) == 0;
		}

		std::vector<std::int32_t> IntArray(const Variable& v)
		{
			std::vector<std::int32_t> out;
			if (!v.IsArray()) return out;
			auto arr = v.GetArray();
			if (!arr) return out;
			for (std::uint32_t i = 0; i < arr->size(); ++i) out.push_back((*arr)[i].GetSInt());
			return out;
		}

		std::vector<std::string> StrArray(const Variable& v)
		{
			std::vector<std::string> out;
			if (!v.IsArray()) return out;
			auto arr = v.GetArray();
			if (!arr) return out;
			for (std::uint32_t i = 0; i < arr->size(); ++i) {
				auto& e = (*arr)[i];
				out.emplace_back(e.IsString() ? std::string(e.GetString()) : std::string());
			}
			return out;
		}

		void Observe(IFunction* self, const std::string& name, Stack* stack)
		{
			auto frame = stack->top;
			if (!frame || frame->owningFunction.get() != self) return;
			const auto n = self->GetParamCount();
			if (n < 2) return;
			const auto page = stack->GetPageForFrame(frame);
			auto& vMenu = stack->GetStackFrameVariable(frame, 0, page);
			auto& vTarget = stack->GetStackFrameVariable(frame, 1, page);
			if (!vMenu.IsString() || !vTarget.IsString()) return;
			if (!IEquals(vMenu.GetString(), "Journal Menu")) return;
			std::string_view target = vTarget.GetString();
			if (target.size() < kRoot.size() || !IEquals(target.substr(0, kRoot.size()), kRoot)) return;

			UiCall c;
			c.fn = name;
			c.target = std::string(target.substr(kRoot.size()));
			if (auto prev = frame->previousFrame; prev && prev->self.IsObject()) c.caller = prev->self.GetObject().get();
			if (n >= 3) {
				auto& a = stack->GetStackFrameVariable(frame, 2, page);
				if (name == "SetInt") c.i = a.GetSInt();
				else if (name == "SetFloat") c.f = a.GetFloat();
				else if (name == "SetString" || name == "InvokeString") c.s = a.IsString() ? std::string(a.GetString()) : std::string();
				else if (name == "InvokeIntA") c.ia = IntArray(a);
				else if (name == "InvokeStringA") c.sa = StrArray(a);
			}
			MCM::OnUiCall(c);
		}

		IFunction::CallResult HookedCall(IFunction* self, const BSTSmartPointer<Stack>& stack, ErrorLogger* logger, RE::BSScript::Internal::VirtualMachine* vm, bool arg4)
		{
			auto vtbl = *reinterpret_cast<void***>(self);
			Call_t orig = g_origCall;  // all patched vtables had the same original (checked in Install)
			for (auto& [v, o] : g_vtables)
				if (v == vtbl) orig = o;
			if (vtbl == g_helperVtbl.load()) orig = g_helperOrig.load();
			if (!orig) {
				static std::atomic_int warned{ 0 };
				if (warned++ < 5) logger::error("HookedCall: no original for vtable {:X}", reinterpret_cast<std::uintptr_t>(vtbl));
				return IFunction::CallResult::kFailedAbort;
			}
			if (self == g_setMenuOptions && stack) {
				try {
					ObserveSetMenuOptions(self, stack.get());
				} catch (...) {
					logger::error("watch SetMenuOptions: exception while reading the arguments");
				}
			} else if (MCM::SessionActive() && stack) {
				for (auto& [f, name] : g_watched) {
					if (f != self) continue;
					try {
						Observe(self, name, stack.get());
					} catch (...) {
						logger::error("watch {}: exception while reading the arguments", name);
					}
					break;
				}
			}
			return orig(self, stack, logger, vm, arg4);
		}

		bool g_installed = false;
	}

	void Install()
	{
		if (g_installed) return;
		auto vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
		if (!vm) return;
		BSTSmartPointer<ObjectTypeInfo> type;
		if (!vm->GetScriptObjectType1("UI", type) || !type || !type->IsLinked()) {
			logger::error("UI script type not available - watcher not installed");
			return;
		}
		static const std::array<std::string_view, 7> wanted{ "SetInt", "SetFloat", "SetString", "Invoke", "InvokeString", "InvokeIntA", "InvokeStringA" };
		auto funcs = type->GetGlobalFuncIter();
		for (std::uint32_t i = 0; funcs && i < type->GetNumGlobalFuncs(); ++i) {
			auto f = funcs[i].func.get();
			if (!f || !f->GetIsNative()) continue;
			std::string fname = f->GetName().c_str();
			for (auto w : wanted) {
				if (!IEquals(fname, w)) continue;
				logger::info("  watching UI.{}", w);
				f->IncRef();  // never freed while hooked
				g_watched.emplace_back(f, std::string(w));
				auto vtbl = *reinterpret_cast<void***>(f);
				bool known = false;
				for (auto& [v, o] : g_vtables) known = known || v == vtbl;
				if (!known) g_vtables.emplace_back(vtbl, reinterpret_cast<Call_t>(vtbl[kCallSlot]));
			}
		}
		// all originals must be the same function (the game's NativeFunctionBase::Call); otherwise do not patch at all
		for (auto& [vtbl, orig] : g_vtables) {
			logger::info("  vtable {:X} Call {:X}", reinterpret_cast<std::uintptr_t>(vtbl), reinterpret_cast<std::uintptr_t>(orig));
			if (!orig || (g_origCall && orig != g_origCall)) {
				logger::error("UI watcher: different or missing Call implementations - not installed");
				g_vtables.clear();
				g_watched.clear();
				g_origCall = nullptr;
				return;
			}
			g_origCall = orig;
		}
		// patch only after both tables are complete
		for (auto& [vtbl, orig] : g_vtables) REL::safe_write(reinterpret_cast<std::uintptr_t>(&vtbl[kCallSlot]), reinterpret_cast<std::uintptr_t>(&HookedCall));
		g_installed = !g_watched.empty();
		logger::info("UI watcher: {} of {} functions, {} vtables", g_watched.size(), wanted.size(), g_vtables.size());

		// MCM Helper (optional): watch MCM_ConfigBase.SetMenuOptions the same way. Its native object lives in MCMHelper.dll,
		// so its vtable and original Call are its own; they are kept apart from the UI ones.
		BSTSmartPointer<ObjectTypeInfo> helper;
		if (!g_installed || !vm->GetScriptObjectType1("MCM_ConfigBase", helper) || !helper || !helper->IsLinked()) return;
		auto mfuncs = helper->GetMemberFuncIter();
		for (std::uint32_t i = 0; mfuncs && i < helper->GetNumMemberFuncs(); ++i) {
			auto f = mfuncs[i].func.get();
			if (!f || !f->GetIsNative() || !IEquals(f->GetName().c_str(), "SetMenuOptions")) continue;
			auto vtbl = *reinterpret_cast<void***>(f);
			auto orig = reinterpret_cast<Call_t>(vtbl[kCallSlot]);
			if (!orig) break;
			bool known = false;
			for (auto& [v, o] : g_vtables) known = known || v == vtbl;
			if (known || orig == reinterpret_cast<Call_t>(&HookedCall)) break;  // never chain onto ourselves
			f->IncRef();
			g_setMenuOptions = f;
			g_helperOrig = orig;
			g_helperVtbl = vtbl;  // set before the patch: HookedCall finds the original from the first call on
			REL::safe_write(reinterpret_cast<std::uintptr_t>(&vtbl[kCallSlot]), reinterpret_cast<std::uintptr_t>(&HookedCall));
			logger::info("MCM Helper: watching MCM_ConfigBase.SetMenuOptions (vtable {:X})", reinterpret_cast<std::uintptr_t>(vtbl));
			break;
		}
	}
}
