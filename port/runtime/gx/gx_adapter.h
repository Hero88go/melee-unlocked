// Which GPU the renderer asks for first.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <dxgi1_6.h>
#include <wrl/client.h>
#include "test_env.h"

namespace gx {

// MELEE_TEST_WARP=1 (tests only, never in a YouGame session): the renderer is given Windows' software
// rasteriser (WARP) as its only adapter, so a slow GPU and the fallback paths it takes can be run on
// any machine. The skips of software adapters below let it through.
inline bool test_warp() {
  static const bool on = [] {
    const char* v = host::test_env::getenv("MELEE_TEST_WARP");
    return v && v[0] == '1' && v[1] == '\0';
  }();
  return on;
}

// An adapter the renderer never picks on its own: a software one, unless test_warp() asked for it.
inline bool adapter_skipped(const DXGI_ADAPTER_DESC1& desc) {
  return (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && !test_warp();
}

// The i-th adapter with the fastest GPU first (Windows' "high performance" order), where the
// plain enumeration starts with whichever GPU drives the display. On a laptop with an integrated
// and a dedicated GPU that was the integrated one: a 0.8.85 log shows the game on Intel UHD
// Graphics at 51 fps beside an NVIDIA GPU it never asked for. Older Windows without the newer
// factory keeps the plain order.
inline HRESULT enum_adapter_fastest_first(IDXGIFactory1* factory, UINT i, IDXGIAdapter1** out) {
  if (test_warp()) {
    Microsoft::WRL::ComPtr<IDXGIFactory4> f4;
    if (i > 0) return DXGI_ERROR_NOT_FOUND;
    if (SUCCEEDED(factory->QueryInterface(IID_PPV_ARGS(&f4)))) return f4->EnumWarpAdapter(IID_PPV_ARGS(out));
  }
  Microsoft::WRL::ComPtr<IDXGIFactory6> newer;
  if (SUCCEEDED(factory->QueryInterface(IID_PPV_ARGS(&newer))))
    return newer->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(out));
  return factory->EnumAdapters1(i, out);
}

}  // namespace gx
