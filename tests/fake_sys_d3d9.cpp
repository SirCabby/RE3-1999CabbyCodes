// A made-up Direct3D 9 in the system's place, for tests/test_adopt.cpp's "3dd" mode: what the stand-in for the Resident
// Evil 3DD Mod's d3d9.dll (tests/fake_3dd.cpp) loads by full path, as 3DD loads <system folder>\d3d9.dll. No display is
// needed. IDirect3D9 objects share one vtable, and so do swap chains. Devices share one too, as Wine's and DXVK's do -
// or, with RE3CC_FAKE_SYS_HEAP=1 in the environment when a device is made, each gets a vtable of its own on the heap,
// as Windows' d3d9.dll gives them. Every function the test, the mod or the stand-in calls counts its calls in the
// structure FakeSysCounts() answers. There is no back buffer, so the mod draws no panel on these frames. Build (into
// the test's folder):
//
//   i686-w64-mingw32-g++ -std=c++20 -O2 -shared -static -Wl,--kill-at tests/fake_sys_d3d9.cpp -o <dir>/fake_sys_d3d9.dll
#include <windows.h>
#include <d3d9.h>

#include <cstring>

struct FakeSysCounts {
  LONG creates9, devices, released_devices, add_chains;
  LONG device_presents, chain_presents, resets, test_levels;
  LONG begin_scenes, end_scenes, clears, draws, stretch_rects, color_fills, set_targets, viewports;
};

namespace {

FakeSysCounts g_n = {};

struct Object {
  void** vt;
  LONG refs;
};
struct Device;
struct Chain : Object {
  Device* device;
  D3DPRESENT_PARAMETERS pp;
};
struct Device : Object {
  Chain chain;
  bool released;
};

// IDirect3D9 has 17 slots, IDirect3DDevice9 119, IDirect3DSwapChain9 10. Data, not constants: hooks write them. A slot
// no caller here uses stays 0, so a call into it shows up as a crash rather than as a wrong answer.
void* g_d3d_vt[17] = {};
void* g_device_vt[119] = {};
void* g_chain_vt[10] = {};

HRESULT __stdcall query(Object*, REFIID, void** out) {
  if (out) *out = nullptr;
  return E_NOINTERFACE;
}
ULONG __stdcall add_ref(Object* o) { return static_cast<ULONG>(InterlockedIncrement(&o->refs)); }
ULONG __stdcall release(Object* o) { return static_cast<ULONG>(InterlockedDecrement(&o->refs)); }  // never freed
ULONG __stdcall device_release(Device* d) {
  const LONG n = InterlockedDecrement(&d->refs);
  if (n == 0 && !d->released) {
    d->released = true;
    InterlockedIncrement(&g_n.released_devices);
  }
  return static_cast<ULONG>(n);
}

HRESULT __stdcall d3d_create_device(Object*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS* pp, Device** out) {
  if (!pp || !out) return D3DERR_INVALIDCALL;
  auto* d = new Device{};
  char heap[8] = "";
  GetEnvironmentVariableA("RE3CC_FAKE_SYS_HEAP", heap, sizeof(heap));
  if (heap[0] == '1') {
    auto** own = new void*[119];
    std::memcpy(own, g_device_vt, sizeof(g_device_vt));
    d->vt = own;
  } else {
    d->vt = g_device_vt;
  }
  d->refs = 1;
  d->chain.vt = g_chain_vt;
  d->chain.refs = 1;
  d->chain.device = d;
  d->chain.pp = *pp;
  *out = d;
  InterlockedIncrement(&g_n.devices);
  return D3D_OK;
}

HRESULT __stdcall device_test_level(Device*) {
  InterlockedIncrement(&g_n.test_levels);
  return D3D_OK;
}
HRESULT __stdcall device_create_chain(Device* d, D3DPRESENT_PARAMETERS* pp, Chain** out) {
  if (!pp || !out) return D3DERR_INVALIDCALL;
  auto* c = new Chain{};
  c->vt = g_chain_vt;
  c->refs = 1;
  c->device = d;
  c->pp = *pp;
  *out = c;
  InterlockedIncrement(&g_n.add_chains);
  return D3D_OK;
}
HRESULT __stdcall device_get_swap(Device* d, UINT i, Chain** out) {
  if (i != 0 || !out) return D3DERR_INVALIDCALL;
  add_ref(&d->chain);
  *out = &d->chain;
  return D3D_OK;
}
HRESULT __stdcall device_reset(Device* d, D3DPRESENT_PARAMETERS* pp) {
  if (!pp) return D3DERR_INVALIDCALL;
  d->chain.pp = *pp;
  InterlockedIncrement(&g_n.resets);
  return D3D_OK;
}
HRESULT __stdcall device_present(Device*, const RECT*, const RECT*, HWND, const RGNDATA*) {
  InterlockedIncrement(&g_n.device_presents);
  return D3D_OK;
}
HRESULT __stdcall device_back_buffer(Device*, UINT, UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface9** out) {
  if (out) *out = nullptr;
  return D3DERR_INVALIDCALL;  // no surfaces here: no panel is drawn on these frames
}
HRESULT __stdcall device_stretch_rect(Device*, IDirect3DSurface9*, const RECT*, IDirect3DSurface9*, const RECT*,
                                      D3DTEXTUREFILTERTYPE) {
  InterlockedIncrement(&g_n.stretch_rects);
  return D3D_OK;
}
HRESULT __stdcall device_color_fill(Device*, IDirect3DSurface9*, const RECT*, D3DCOLOR) {
  InterlockedIncrement(&g_n.color_fills);
  return D3D_OK;
}
HRESULT __stdcall device_set_target(Device*, DWORD, IDirect3DSurface9*) {
  InterlockedIncrement(&g_n.set_targets);
  return D3D_OK;
}
HRESULT __stdcall device_begin_scene(Device*) {
  InterlockedIncrement(&g_n.begin_scenes);
  return D3D_OK;
}
HRESULT __stdcall device_end_scene(Device*) {
  InterlockedIncrement(&g_n.end_scenes);
  return D3D_OK;
}
HRESULT __stdcall device_clear(Device*, DWORD, const D3DRECT*, DWORD, D3DCOLOR, float, DWORD) {
  InterlockedIncrement(&g_n.clears);
  return D3D_OK;
}
HRESULT __stdcall device_viewport(Device*, const D3DVIEWPORT9*) {
  InterlockedIncrement(&g_n.viewports);
  return D3D_OK;
}
HRESULT __stdcall device_draw(Device*, D3DPRIMITIVETYPE, UINT, UINT) {
  InterlockedIncrement(&g_n.draws);
  return D3D_OK;
}
HRESULT __stdcall device_draw_indexed(Device*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT) {
  InterlockedIncrement(&g_n.draws);
  return D3D_OK;
}
HRESULT __stdcall device_draw_up(Device*, D3DPRIMITIVETYPE, UINT, const void*, UINT) {
  InterlockedIncrement(&g_n.draws);
  return D3D_OK;
}
HRESULT __stdcall device_draw_indexed_up(Device*, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*, D3DFORMAT,
                                         const void*, UINT) {
  InterlockedIncrement(&g_n.draws);
  return D3D_OK;
}

HRESULT __stdcall chain_present(Chain*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD) {
  InterlockedIncrement(&g_n.chain_presents);
  return D3D_OK;
}
HRESULT __stdcall chain_back_buffer(Chain*, UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface9** out) {
  if (out) *out = nullptr;
  return D3DERR_INVALIDCALL;
}
HRESULT __stdcall chain_get_device(Chain* c, Device** out) {
  if (!out) return D3DERR_INVALIDCALL;
  add_ref(c->device);
  *out = c->device;
  return D3D_OK;
}
HRESULT __stdcall chain_present_parameters(Chain* c, D3DPRESENT_PARAMETERS* out) {
  if (!out) return D3DERR_INVALIDCALL;
  *out = c->pp;
  return D3D_OK;
}

template <typename F>
void* fn(F f) {
  return reinterpret_cast<void*>(f);
}

void set_up() {
  static bool done = false;
  if (done) return;
  done = true;
  g_d3d_vt[0] = g_device_vt[0] = g_chain_vt[0] = fn(&query);
  g_d3d_vt[1] = g_device_vt[1] = g_chain_vt[1] = fn(&add_ref);
  g_d3d_vt[2] = g_chain_vt[2] = fn(&release);
  g_device_vt[2] = fn(&device_release);
  g_d3d_vt[16] = fn(&d3d_create_device);
  g_device_vt[3] = fn(&device_test_level);
  g_device_vt[13] = fn(&device_create_chain);
  g_device_vt[14] = fn(&device_get_swap);
  g_device_vt[16] = fn(&device_reset);
  g_device_vt[17] = fn(&device_present);
  g_device_vt[18] = fn(&device_back_buffer);
  g_device_vt[34] = fn(&device_stretch_rect);
  g_device_vt[35] = fn(&device_color_fill);
  g_device_vt[37] = fn(&device_set_target);
  g_device_vt[41] = fn(&device_begin_scene);
  g_device_vt[42] = fn(&device_end_scene);
  g_device_vt[43] = fn(&device_clear);
  g_device_vt[47] = fn(&device_viewport);
  g_device_vt[81] = fn(&device_draw);
  g_device_vt[82] = fn(&device_draw_indexed);
  g_device_vt[83] = fn(&device_draw_up);
  g_device_vt[84] = fn(&device_draw_indexed_up);
  g_chain_vt[3] = fn(&chain_present);
  g_chain_vt[5] = fn(&chain_back_buffer);
  g_chain_vt[8] = fn(&chain_get_device);
  g_chain_vt[9] = fn(&chain_present_parameters);
}

}  // namespace

extern "C" __declspec(dllexport) IDirect3D9* WINAPI Direct3DCreate9(UINT) {
  set_up();
  InterlockedIncrement(&g_n.creates9);
  return reinterpret_cast<IDirect3D9*>(new Object{g_d3d_vt, 1});
}

extern "C" __declspec(dllexport) FakeSysCounts* FakeSysCountsOf() { return &g_n; }
// The class vtables, for the test's checks.
extern "C" __declspec(dllexport) void** FakeSysDeviceClass() { return g_device_vt; }
extern "C" __declspec(dllexport) void** FakeSysChainClass() { return g_chain_vt; }
extern "C" __declspec(dllexport) void** FakeSysD3DClass() { return g_d3d_vt; }
