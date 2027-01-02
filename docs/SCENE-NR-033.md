# Experimental Win64 scene neural rendering

This developer build option is off by default. Build on MSYS2 UCRT64 with
"make SDL3=system SCENE_NR=033 build/mhguxx-relink.exe". Use a scene filter
owned by diffuse-gi with sceneColor enabled. Only the Win64 SCENE_NR=033 build registers
`rm.scene_nr_status()` for Lua. Check that the function exists before calling it. Activation still requires a positive mode and
strength, normal composite view and no other split comparison.

Tested on a GeForce RTX 5070 Ti Laptop with driver 617.42, GU 1.4.0, SDR
RGBA8 and MSAA off. The 033 7.0.8 Vulkan bridge and the matching Blackwell
DLSSNR runtime are user-supplied and excluded from this repository. Their
fixed location is LightReconstruction/NR under the executable directory.
Only use trusted components you are authorized to use. The two SHA-256
checks select one tested ABI, and do not establish publisher identity.
No installer, system Vulkan layer, frame generator or SDK is required.

The bridge receives a display-range image, standard (non-reversed) depth
and camera-only previous-minus-current motion at native resolution. It
returns a full-resolution lighting delta before focus blur. Motion from
independently animated objects is unavailable. History resets after a cut,
a gap or a resize. First use can stall during initial model upload. Missing
components or failed calls leave the existing lighting path intact. Resources
are cached for reactivation and released at process exit. When Effekseer
and NR are both built in, each backend runs its own cleanup after the GPU
is idle. The existing post and ray-query conditions apply independently
of NR. Only frames with successful split NR output use its split for
depth-of-field sampling.

The render snapshot adds slots 30 (0 off / 1 on / 2 split), 31 (intensity),
32 (local structure), 33 (tone) and 34 (skin). No change to the native ABI.
Status is 0 before evaluation, 1 for a successful evaluation, -1 for missing
components, -2 for unsupported device, -3 for runtime failure and -4 for
unsupported colour. Check the requested controls as well as the last status.
