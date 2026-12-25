set_xmakever('3.0.1')
-- CommonLibSSE-NG checkout: lib/commonlibsse-ng, or set COMMONLIB_PATH
includes(os.getenv('COMMONLIB_PATH') or 'lib/commonlibsse-ng')

set_project('MCMReplacer')
set_version('1.0.7')

set_languages('c++23')
set_warnings('allextra')
set_policy('package.requires_lock', true)
set_toolset('msvc', 'ninja')

add_rules('mode.debug', 'mode.releasedbg', 'mode.release')

target('MCMReplacer')
    add_deps('commonlibsse-ng')
    set_symbols('debug')
    add_rules('commonlibsse-ng.plugin', {
        name        = 'MCMReplacer',
        author      = 'LencevioX',
        description = 'Fast mod settings menu for every SkyUI MCM, drawn with Prisma UI or Magelight UI; saves and restores settings.'
    })
    add_files('src/**.cpp')
    add_headerfiles('src/**.h')
    add_includedirs('src')
    set_pcxxheader('src/pch.h')

-- MCM Replacer - SKSE Menu Framework Bridge: draws MCM Replacer's menu inside SKSE Menu Framework (own Nexus file)
target('MCMReplacerSMF')
    set_version('1.0.2')
    add_deps('commonlibsse-ng')
    set_symbols('debug')
    add_rules('commonlibsse-ng.plugin', {
        name        = 'MCMReplacerSMF',
        author      = 'LencevioX',
        description = 'Shows every SkyUI MCM inside SKSE Menu Framework, through MCM Replacer.'
    })
    add_files('smf/**.cpp')
    add_headerfiles('smf/**.h')
    add_includedirs('smf')
    set_pcxxheader('smf/pch.h')
