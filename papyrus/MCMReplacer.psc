Scriptname MCMReplacer Hidden
{MCM Replacer: opens the private mod settings menu (SKSE plugin MCMReplacer.dll).}

Function Open() global native

; automated tests only: "modname|<mod>", "page|<i>", "sel|<i>", "slider|<i>", "sliderok|<i>|<v>", "list", "close"
Function Test(String a) global native
