// N+ recomp - title-level hooks.
//
// Rendering hooks live in d3d/engine_bridge.cpp. This file holds the rest.
//
// Licensing: XBLA titles ask XAM for their license mask. The launcher writes
// kernel.license_mask = 0xFFFFFFFF to nplus.toml, which ReXGlue's
// XamContentGetLicenseMask returns, so the full game (not the trial) runs.
//
// Downloadable content: the launcher copies the level-pack packages to
// user/0000000000000000/5841085C/00000002/, where ReXGlue's XAM content
// manager enumerates and mounts them the same way the console does.

#include "generated/default/nplus_funcs.h"

#include <rex/ppc/hook.h>
