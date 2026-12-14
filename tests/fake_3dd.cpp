// A stand-in for the Resident Evil 3DD Mod's d3d9.dll (Nexus Mods, residentevil3nemesis mod 136, 1.50; its source is
// published at github.com/Suneater101/re3dd), for tests/test_adopt.cpp's "3dd" mode. 3DD's installer puts it in the
// game's english folder, where GOG's wrapper's Direct3DCreate9 import binds to it, as here. It does what 3DD's
// src/proxy.cpp and src/focus_guard.h do with Direct3D 9 (read 2026-12-12), in the same order:
// - Direct3DCreate9: at the first call, init(): GetModuleHandleA("ddraw.dll") for GOG's wrapper, whose code it checks
//   and patches (3DD's installGameHooks) - with the mod in front that answers the mod's proxy - and the system's
//   d3d9.dll loaded by full path (here RE3CC_FAKE_SYSTEM_D3D9, the made-up one: tests/fake_sys_d3d9.cpp). Every call:
//   resources tied to its device released (ReleaseAtDirect3DCreate), GetProcAddress(system, "Direct3DCreate9") asked
//   again, the IDirect3D9 made, and CreateDevice (16) written into the IDirect3D9's vtable in place, after a copy of
//   that vtable is taken the first time it is seen (cloneTable: the copy is what its hooks call, for good);
// - CreateDevice: on through the copy's slot 16, then hookDevice: a copy of the device's vtable as it is (again once per
//   vtable), and in place in it TestCooperativeLevel 3, Reset 16, StretchRect 34, ColorFill 35, SetRenderTarget 37,
//   EndScene 42, Clear 43, SetViewport 47 and the four draws 81..84 (Present 17 too with RE3CC_FAKE_3DD_TRACE=1, as
//   pilot.ini's trace=1 does); the slots it changed are its "device hooks". Then HookSwapChain: GetSwapChain(0) through
//   the device and the swap chain's Present (3) hooked in place in whatever vtable that swap chain has, the slot's
//   function kept as the one to call on, unless the slot is its hook already;
// - keepDeviceHooks, each scene frame (Fake3DDFrame here, which the test calls once a frame): when the game's device
//   has another vtable than the one it hooked, a copy of that one is taken as the originals and its hooks written into
//   it; otherwise each of its slots that holds something else takes that as the original and gets its hook back.
// Each hook counts its calls and its depth on the thread: past 6 deep it is calling itself round a loop - the stack
// overflow 3DD and the mod would make in the game - and it records the slot and fails the call instead.
// What happened is in the structure Fake3DDStateOf() answers. With RE3CC_FAKE_3DD_EARLY=1 in the environment as it
// loads, it takes kernel32's GetProcAddress and GetModuleHandleA in its DllMain and calls those, not its imports: a
// d3d9.dll whose lookups the mod cannot hook, which it cannot get beneath. Build (into the test's folder, as d3d9.dll):
//
//   i686-w64-mingw32-g++ -std=c++20 -O2 -shared -static -Wl,--kill-at tests/fake_3dd.cpp -o <dir>/d3d9.dll
#include <windows.h>
#include <d3d9.h>

#include <cstring>
#include <unordered_map>
#include <utility>
#include <vector>

struct Fake3DDState {
  HMODULE ddraw_seen;       // what GetModuleHandleA("ddraw.dll") answered at init
  void* system_create9;     // what GetProcAddress(system d3d9, "Direct3DCreate9") answered, the last time
  LONG inits, creates9, create_devices, unknown_d3d, hooked_devices, swap_hooks, table_changes, restores, releases;
  LONG loop_slot;           // the first hook found calling itself round a loop (-1 none; 200 the swap chain's Present)
  LONG calls[128];          // the device hooks' calls, by slot
  LONG swap_presents;
};

namespace {

Fake3DDState g_s = {nullptr, nullptr, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, {}, 0};

struct Object {
  void** original;
  void** hooked;
  DWORD protection;
};
std::unordered_map<void**, void**> originalTables;
std::unordered_map<void*, Object> devices, d3ds;
IDirect3DDevice9* gameDevice = nullptr;
HMODULE realModule = nullptr;
std::vector<std::pair<unsigned, void*>> deviceHooks;
CRITICAL_SECTION g_cs;  // 3DD's recursive mutex

struct Lock {
  Lock() { EnterCriticalSection(&g_cs); }
  ~Lock() { LeaveCriticalSection(&g_cs); }
};

thread_local int t_depth[256];
struct Depth {
  int slot;
  bool loop;
  explicit Depth(int s) : slot(s) {
    loop = ++t_depth[s] > 6;
    if (loop) InterlockedCompareExchange(&g_s.loop_slot, s, -1);
  }
  ~Depth() { --t_depth[slot]; }
};

Object cloneTable(void* p, size_t n) {
  auto table = *static_cast<void***>(p);
  auto it = originalTables.find(table);
  void** copy;
  if (it == originalTables.end()) {
    copy = new void*[n];
    std::memcpy(copy, table, n * sizeof(void*));
    originalTables.emplace(table, copy);
  } else {
    copy = it->second;
  }
  DWORD old = 0;
  VirtualProtect(table, n * sizeof(void*), PAGE_READWRITE, &old);
  return {copy, table, old};
}

template <class F>
F method(Object& o, size_t index) {
  return reinterpret_cast<F>(o.original[index]);
}

Object& deviceObject(IDirect3DDevice9* d) {
  auto it = devices.find(d);
  if (it != devices.end()) return it->second;
  static Object other;
  void** table = *reinterpret_cast<void***>(d);
  auto found = originalTables.find(table);
  other = {found != originalTables.end() ? found->second : table, table, 0};
  return other;
}

void count(int slot) {
  if (slot >= 0 && slot < 128) InterlockedIncrement(&g_s.calls[slot]);
}

// ---- the device hooks ----
#define HOOK_BODY(slot, Fn, ...)                       \
  Lock lock;                                           \
  Depth depth(slot);                                   \
  if (depth.loop) return E_FAIL;                       \
  count(slot);                                         \
  return method<Fn>(deviceObject(d), slot)(__VA_ARGS__)

using TestFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*);
using ResetFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using StretchFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, IDirect3DSurface9*, const RECT*, IDirect3DSurface9*,
                                              const RECT*, D3DTEXTUREFILTERTYPE);
using FillFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, IDirect3DSurface9*, const RECT*, D3DCOLOR);
using TargetFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*);
using EndFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*);
using ClearFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, DWORD, const D3DRECT*, DWORD, D3DCOLOR, float, DWORD);
using ViewportFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const D3DVIEWPORT9*);
using DrawFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT);
using DrawIndexedFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
using DrawUpFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, const void*, UINT);
using DrawIndexedUpFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*,
                                                    D3DFORMAT, const void*, UINT);

HRESULT STDMETHODCALLTYPE testLevelHook(IDirect3DDevice9* d) { HOOK_BODY(3, TestFn, d); }
HRESULT STDMETHODCALLTYPE resetDeviceHook(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* p) { HOOK_BODY(16, ResetFn, d, p); }
HRESULT STDMETHODCALLTYPE present(IDirect3DDevice9* d, const RECT* s, const RECT* t, HWND h, const RGNDATA* r) {
  HOOK_BODY(17, PresentFn, d, s, t, h, r);
}
HRESULT STDMETHODCALLTYPE stretchRectHook(IDirect3DDevice9* d, IDirect3DSurface9* a, const RECT* b, IDirect3DSurface9* c,
                                          const RECT* e, D3DTEXTUREFILTERTYPE f) {
  HOOK_BODY(34, StretchFn, d, a, b, c, e, f);
}
HRESULT STDMETHODCALLTYPE colorFillHook(IDirect3DDevice9* d, IDirect3DSurface9* s, const RECT* r, D3DCOLOR c) {
  HOOK_BODY(35, FillFn, d, s, r, c);
}
HRESULT STDMETHODCALLTYPE setRenderTargetHook(IDirect3DDevice9* d, DWORD i, IDirect3DSurface9* s) {
  HOOK_BODY(37, TargetFn, d, i, s);
}
HRESULT STDMETHODCALLTYPE endSceneHook(IDirect3DDevice9* d) { HOOK_BODY(42, EndFn, d); }
HRESULT STDMETHODCALLTYPE clearHook(IDirect3DDevice9* d, DWORD n, const D3DRECT* r, DWORD f, D3DCOLOR c, float z, DWORD s) {
  HOOK_BODY(43, ClearFn, d, n, r, f, c, z, s);
}
HRESULT STDMETHODCALLTYPE setViewportHook(IDirect3DDevice9* d, const D3DVIEWPORT9* v) { HOOK_BODY(47, ViewportFn, d, v); }
HRESULT STDMETHODCALLTYPE drawPrimitive(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT s, UINT n) {
  HOOK_BODY(81, DrawFn, d, t, s, n);
}
HRESULT STDMETHODCALLTYPE drawIndexed(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, INT b, UINT m, UINT v, UINT s, UINT n) {
  HOOK_BODY(82, DrawIndexedFn, d, t, b, m, v, s, n);
}
HRESULT STDMETHODCALLTYPE drawUP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT n, const void* v, UINT stride) {
  HOOK_BODY(83, DrawUpFn, d, t, n, v, stride);
}
HRESULT STDMETHODCALLTYPE drawIndexedUP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT m, UINT v, UINT n, const void* i,
                                        D3DFORMAT f, const void* data, UINT stride) {
  HOOK_BODY(84, DrawIndexedUpFn, d, t, m, v, n, i, f, data, stride);
}

// ---- focus_guard.h: the swap chain's Present ----
using SwapPresentFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*,
                                                  DWORD);
SwapPresentFn nextSwapPresent = nullptr;
HRESULT STDMETHODCALLTYPE SwapPresentHook(IDirect3DSwapChain9* chain, const RECT* s, const RECT* t, HWND h,
                                          const RGNDATA* r, DWORD flags) {
  Depth depth(200);
  if (depth.loop) return E_FAIL;
  InterlockedIncrement(&g_s.swap_presents);
  return nextSwapPresent(chain, s, t, h, r, flags);
}
void HookSwapChain(IDirect3DDevice9* device) {
  IDirect3DSwapChain9* chain = nullptr;
  if (FAILED(device->GetSwapChain(0, &chain)) || !chain) return;
  void** table = *reinterpret_cast<void***>(chain);
  if (table[3] != reinterpret_cast<void*>(SwapPresentHook)) {
    DWORD protection = 0, unused = 0;
    if (VirtualProtect(&table[3], sizeof(void*), PAGE_READWRITE, &protection)) {
      nextSwapPresent = reinterpret_cast<SwapPresentFn>(table[3]);
      table[3] = reinterpret_cast<void*>(SwapPresentHook);
      VirtualProtect(&table[3], sizeof(void*), protection, &unused);
      InterlockedIncrement(&g_s.swap_hooks);
    }
  }
  chain->Release();
}

void hookDevice(IDirect3DDevice9* d) {
  gameDevice = d;
  auto o = cloneTable(d, 119);
  o.hooked[16] = reinterpret_cast<void*>(resetDeviceHook);
  char trace[8] = "";
  GetEnvironmentVariableA("RE3CC_FAKE_3DD_TRACE", trace, sizeof(trace));
  if (trace[0] == '1') o.hooked[17] = reinterpret_cast<void*>(present);
  o.hooked[42] = reinterpret_cast<void*>(endSceneHook);
  o.hooked[81] = reinterpret_cast<void*>(drawPrimitive);
  o.hooked[82] = reinterpret_cast<void*>(drawIndexed);
  o.hooked[83] = reinterpret_cast<void*>(drawUP);
  o.hooked[84] = reinterpret_cast<void*>(drawIndexedUP);
  o.hooked[34] = reinterpret_cast<void*>(stretchRectHook);
  o.hooked[35] = reinterpret_cast<void*>(colorFillHook);
  o.hooked[37] = reinterpret_cast<void*>(setRenderTargetHook);
  o.hooked[43] = reinterpret_cast<void*>(clearHook);
  o.hooked[47] = reinterpret_cast<void*>(setViewportHook);
  o.hooked[3] = reinterpret_cast<void*>(testLevelHook);  // re3focus::HookDeviceTable
  deviceHooks.clear();
  for (unsigned i = 0; i < 119; ++i)
    if (o.hooked[i] != o.original[i]) deviceHooks.push_back({i, o.hooked[i]});
  devices.erase(d);
  devices.emplace(d, o);
  DWORD unused;
  VirtualProtect(o.hooked, 119 * sizeof(void*), o.protection, &unused);
  InterlockedIncrement(&g_s.hooked_devices);
  HookSwapChain(d);
}

void releaseDeviceBoundResources() {
  InterlockedIncrement(&g_s.releases);
  gameDevice = nullptr;
}

using CreateDeviceFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*,
                                                   IDirect3DDevice9**);
HRESULT STDMETHODCALLTYPE createDevice(IDirect3D9* d, UINT a, D3DDEVTYPE t, HWND h, DWORD flags,
                                       D3DPRESENT_PARAMETERS* p, IDirect3DDevice9** out) {
  Lock lock;
  Depth depth(116);  // IDirect3D9's slot 16, kept apart from the device's
  if (depth.loop) return E_FAIL;
  InterlockedIncrement(&g_s.create_devices);
  if (gameDevice) releaseDeviceBoundResources();
  auto it = d3ds.find(d);
  if (it == d3ds.end()) {  // 3DD's d3ds.at(d) would throw here
    InterlockedIncrement(&g_s.unknown_d3d);
    return D3DERR_INVALIDCALL;
  }
  auto create = method<CreateDeviceFn>(it->second, 16);
  const HRESULT hr = create(d, a, t, h, flags, p, out);
  if (SUCCEEDED(hr)) hookDevice(*out);
  return hr;
}

// RE3CC_FAKE_3DD_EARLY: kernel32's own, taken before anything could hook the imports.
using GpaFn = FARPROC(WINAPI*)(HMODULE, LPCSTR);
using GmhFn = HMODULE(WINAPI*)(LPCSTR);
GpaFn g_gpa = nullptr;
GmhFn g_gmh = nullptr;
FARPROC lookup(HMODULE m, const char* name) { return g_gpa ? g_gpa(m, name) : GetProcAddress(m, name); }

bool g_inited = false;
void init() {
  if (g_inited) return;
  g_inited = true;
  InitializeCriticalSection(&g_cs);
  ++g_s.inits;
  g_s.ddraw_seen = g_gmh ? g_gmh("ddraw.dll") : GetModuleHandleA("ddraw.dll");
  char path[MAX_PATH] = "";
  if (!GetEnvironmentVariableA("RE3CC_FAKE_SYSTEM_D3D9", path, sizeof(path))) {
    GetSystemDirectoryA(path, MAX_PATH);
    lstrcatA(path, "\\d3d9.dll");
  }
  realModule = LoadLibraryA(path);
}

}  // namespace

// What 3DD calls each scene frame (its background hook): keepDeviceHooks().
extern "C" __declspec(dllexport) void Fake3DDFrame() {
  if (!g_inited) return;
  Lock lock;
  if (!gameDevice || deviceHooks.empty()) return;
  auto it = devices.find(gameDevice);
  if (it == devices.end()) return;
  auto& o = it->second;
  void** table = *reinterpret_cast<void***>(gameDevice);
  if (table != o.hooked) {
    // a table of its own now: hook it too, with its own originals
    auto other = cloneTable(gameDevice, 119);
    for (const auto& h : deviceHooks) other.hooked[h.first] = h.second;
    DWORD unused;
    VirtualProtect(other.hooked, 119 * sizeof(void*), other.protection, &unused);
    o = other;
    InterlockedIncrement(&g_s.table_changes);
    return;
  }
  bool open = false;
  DWORD protection = 0;
  for (const auto& h : deviceHooks) {
    if (table[h.first] == h.second) continue;
    if (!open) {
      open = VirtualProtect(table, 119 * sizeof(void*), PAGE_READWRITE, &protection) != FALSE;
      if (!open) return;
    }
    o.original[h.first] = table[h.first];
    table[h.first] = h.second;
    InterlockedIncrement(&g_s.restores);
  }
  if (open) {
    DWORD unused;
    VirtualProtect(table, 119 * sizeof(void*), protection, &unused);
  }
}

extern "C" __declspec(dllexport) Fake3DDState* Fake3DDStateOf() { return &g_s; }

extern "C" __declspec(dllexport) IDirect3D9* WINAPI Direct3DCreate9(UINT sdk) {
  init();
  Lock lock;
  InterlockedIncrement(&g_s.creates9);
  if (gameDevice) releaseDeviceBoundResources();  // re3focus::ReleaseAtDirect3DCreate
  auto f = reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(lookup(realModule, "Direct3DCreate9"));
  g_s.system_create9 = reinterpret_cast<void*>(f);
  if (!f) return nullptr;
  auto d = f(sdk);
  if (d) {
    auto o = cloneTable(d, 17);
    o.hooked[16] = reinterpret_cast<void*>(createDevice);
    d3ds.emplace(d, o);
    DWORD unused;
    VirtualProtect(o.hooked, 17 * sizeof(void*), o.protection, &unused);
  }
  return d;
}

extern "C" BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    char early[8] = "";
    GetEnvironmentVariableA("RE3CC_FAKE_3DD_EARLY", early, sizeof(early));
    if (early[0] == '1') {
      HMODULE k = GetModuleHandleA("kernel32.dll");
      g_gpa = reinterpret_cast<GpaFn>(GetProcAddress(k, "GetProcAddress"));
      g_gmh = reinterpret_cast<GmhFn>(GetProcAddress(k, "GetModuleHandleA"));
    }
  }
  return TRUE;
}
