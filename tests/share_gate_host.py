"""Build a portable host for the exact TS capture and hold functions. No TS server/AGC is simulated.
The only mocks are Windows' monotonic clock, TS host API (see fixture), disabled denoise and optional
recording (tested separately). With the target toolchain, the fixture also links the actual COFF objects.
Usage: python3 tests/share_gate_host.py [other-checkout] [--old]
"""
from pathlib import Path
import sys, subprocess, tempfile
S=Path(__file__).resolve().parent
R=Path(next((a for a in sys.argv[1:] if not a.startswith('--')),S.parent)).resolve()
for edition in ('audio','screen'):
 with tempfile.TemporaryDirectory() as m:
  tmp=Path(m); src=R/edition/'src'; p=(src/'plugin.cpp').read_text(); anchor=p.index('void ts3plugin_onEditCapturedVoiceDataEvent(')
  end=p.index('} // namespace la',anchor)+len('} // namespace la')
  (tmp/'windows.h').write_text('#pragma once\n#include <cstdint>\nusing DWORD=uint32_t;inline uint64_t testClock=100;inline uint64_t GetTickCount64(){return testClock;}inline DWORD GetTickCount(){return DWORD(testClock);}\n')
  shim=r'''
#include "common.h"
#include "ts3_bridge.h"
#include "teamspeak/public_definitions.h"
#include "teamspeak/public_errors.h"
#include "teamlog/logtypes.h"
#include "ts3_functions.h"
#include <algorithm>
#include <cstring>
#include <cmath>
static TS3Functions ts3Functions{};
static std::atomic_flag g_audioCallbackBusy=ATOMIC_FLAG_INIT;
static std::atomic<bool> g_pluginStopping{false};
struct AudioCallbackGuard{~AudioCallbackGuard(){g_audioCallbackBusy.clear();}};
namespace la {
SharedState& State(){static SharedState s;return s;}
bool ProcessDenoise(uint64,short*,int,int){return false;}
namespace diag {struct CaptureMeter{template<class...A> CaptureMeter(A&&...){} void afterDenoise(bool){} void application(const short*,size_t){} void clip(){}};}
}
static int g_diagnostics=0;
extern "C" void ts3plugin_setFunctionPointers(TS3Functions f){ts3Functions=f;}
extern "C" void ts3plugin_onEditCapturedVoiceDataEvent(uint64,short*,int,int,int*);
'''
  (tmp/'host.cpp').write_text(shim+p[anchor:end]+'\n#include "'+str(S/'share_gate_host.cpp')+'"\n')
  exe=tmp/'run';subprocess.run(['g++','-std=c++17','-O2','-I'+str(tmp),'-I'+str(src),'-I'+str(R/'third_party/ts3sdk'),*(['-DOLD_PLUGIN'] if '--old' in sys.argv else []),str(tmp/'host.cpp'),'-o',str(exe)],check=True)
  print(edition,flush=True);subprocess.run([str(exe)],check=True)
