// Port 2631: the depth resolve of a view whose pixels are a multisampled target's samples, where that target has one sample a pixel on this
// machine (msaa_level 1); see depth_resolve.hlsli.
#define DEPTH_RESOLVE_MS 0
#define DEPTH_RESOLVE_SAMPLES 1
#include "depth_resolve.hlsli"
