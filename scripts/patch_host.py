"""Splinter Cell changes to the copied GTA host. Run after make_host.py; safe to run twice."""
p='host/base/vcs_profile.cpp'; s=open(p).read()
def sub(a,b):
    global s
    if b in s: return
    assert s.count(a)==1,(s.count(a),a); s=s.replace(a,b)
sub('std::uint64_t display_vblank_index{};\n',
'''std::uint64_t display_vblank_index{};
// Splinter Cell's gameplay loop swaps buffers without ever waiting for vblank.
// A swap with no wait since the previous swap therefore acts as the wait.
bool display_waited_since_swap{};
std::function<void(psprecomp::Runtime &, psprecomp::AllegrexContext &)> display_swap_wait;
''')
sub('''                          << " sync=" << sync << "\\n";
            }
            set_success(ctx);
''','''                          << " sync=" << sync << "\\n";
            }
            set_success(ctx);
            const bool waited = std::exchange(display_waited_since_swap, false);
            if (!waited && address != 0u && display_swap_wait) {
                display_swap_wait(rt, ctx);
                display_waited_since_swap = false;
            }
''')
sub('        if (!ge_async_wait_idle(rt)) return;\n        ++display_vblank_index;\n',
    '        if (!ge_async_wait_idle(rt)) return;\n        ++display_vblank_index;\n        display_waited_since_swap = true;\n')
sub('    runtime.register_hle("sceDisplay", 0x36CDFADEu, wait_vblank);\n',
    '    display_swap_wait = wait_vblank;\n    runtime.register_hle("sceDisplay", 0x36CDFADEu, wait_vblank);\n')
for h in ('functional','utility'):
    if f'#include <{h}>' not in s: s=s.replace('#include <',f'#include <{h}>\n#include <',1)
open(p,'w').write(s)

# Linux window and sound (host/sdl_window.cpp, host/sdl_waveout.hpp)
import re
p='host/base/display_window.cpp'; s=open(p).read()
i=s.rindex('\n#else\n') if '\n#else\n' in s else -1
if '#elif !defined(SCE_SDL)' not in s: s=s[:i]+'\n#elif !defined(SCE_SDL)\n'+s[i+7:]
open(p,'w').write(s)
p='host/base/audio_output.cpp'; s=open(p).read()
sub('#if defined(_WIN32)\n\n#ifndef WIN32_LEAN','#if defined(SCE_SDL)\n#include "sdl_waveout.hpp"\n#endif\n#if defined(_WIN32) || defined(SCE_SDL)\n\n#if !defined(SCE_SDL)\n#ifndef WIN32_LEAN')
sub('#include <mmsystem.h>\n','#include <mmsystem.h>\n#endif\n')
open(p,'w').write(s)
