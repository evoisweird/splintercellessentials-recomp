"""Derive host/ from PSPRecomp's MIT-licensed GTA profile host, dropping GTA-only hooks."""
import os,re,shutil,sys
S='tools/PSPRecomp/profiles/vcs/host/'; D='host/base/'
os.makedirs(D,exist_ok=True)
for f in os.listdir(S):
    if f!='main.cpp': shutil.copyfile(S+f,D+f)
s=open(D+'vcs_profile.cpp').read()
def sub(a,b,n=1):
    global s; c=s.count(a); assert c==n,(c,a[:80]); s=s.replace(a,b)
for a in ('0x08B562D8u, &vcs_sprintf, "vcs_sprintf"','0x088B4FA8u, &vcs_path_hash, "vcs_path_hash"','0x08B1B36Cu, &vcs_load_codec_modules, "vcs_load_codec_modules"'):
    sub('    runtime.register_function('+a+');\n','')
sub('    if (std::getenv("PSPRECOMP_NO_FAST_DEFLATE") == nullptr)\n        runtime.register_function(0x08B648B0u, &vcs_raw_deflate_fast, "vcs_raw_deflate_fast");\n','')
i=s.index('runtime.register_function(kGuestFrameLimiterBranch'); print(s[i-300:i+200])
sub('    install_native_fast_paths(runtime);\n','')
# GTA streaming-thread workaround keyed on thread uid 5
print('uid5 sites',s.count('thread_table.current_uid == 5')); s=s.replace('thread_table.current_uid == 5','false')
print('translate sites',s.count('rt.translate_path('),s.count('runtime.translate_path('))
s=s.replace('rt.translate_path(','sce_resolve(rt, ').replace('runtime.translate_path(','sce_resolve(runtime, ')
sub('            if ((flags & 0x0002u) != 0u) mode |= std::ios::out;\n            std::fstream stream(native, mode);\n','''            if ((flags & 0x0002u) != 0u) {
                mode |= std::ios::out;
                std::error_code create_error;
                const bool exists = std::filesystem::exists(native, create_error);
                if ((flags & 0x0200u) != 0u && !exists) {
                    std::filesystem::create_directories(native.parent_path(), create_error);
                    std::ofstream(native, std::ios::binary);
                }
                if ((flags & 0x0400u) != 0u && exists) std::ofstream(native, std::ios::binary | std::ios::trunc);
                if ((flags & 0x0100u) != 0u) mode |= std::ios::app;
            }
            std::fstream stream(native, mode);
''')
k=s.index('namespace vcs {'); s=s[:k]+'namespace vcs {\nstatic std::filesystem::path sce_resolve(const psprecomp::Runtime &runtime, const std::string &psp_path);\n'+s[k+len('namespace vcs {'):]
s+='\n#include "../sce_hle.inc"\n'
open(D+'vcs_profile.cpp','w').write(s)
