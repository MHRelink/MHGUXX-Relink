# Optional Runtime Mod map light probes

Windows x64, Vulkan, RTX 5070 Ti Laptop GPU, MHGU 1.4.0, 2560×1600, MSAA off.
The test host was built on Relink master at 3388b2eb with the map probe changes
and SCENE_NR=0. It used game library ID 4b4d1775f21a89dc and an isolated save.
The shader and Lua consumer was the published [Light Reconstruction v0.9.0](https://github.com/Daozaa/MHGU-Light-Reconstruction/releases/tag/v0.9.0).

| Check | Result |
| --- | --- |
| Jurassic Frontier, area 2, daytime, empty cache | Published local probes after 89 ms and the full area after 322 ms. |
| F1 refresh in the same area | Published local probes after 100 ms and the full area after 317 ms. All 20 recorded frames during the request had one scene filter draw. |
| Jurassic Frontier, area 6, nighttime | Used the nighttime cache and uploaded it after about 101 ms. |
| Baking disabled, ray queries enabled | Ray queries drew normally and no bake was requested. |
| Headless worker | Preview, completion, cache hits, manual refresh, rapid cancellation and shutdown passed. |

Timings run from the render thread's request to its receipt of the result.
They include frame scheduling and exclude the lighting fade. On the release
host based on a39aa2c5, an earlier sweep generated and reopened caches for
246 of 248 local area archives. One omitted archive had only audio. The
other had no supported nearby terrain in its main stage. The existing
lighting remained available for both.

The Windows host build, native ABI, shader loader, F1 panel and worker tests
passed. The Runtime Mod suite passed 3,519 checks with a UTF-8 manifest
linked to the test executable on this Windows setup. The unmodified test
command stopped at the existing Chinese-path fixture. WAMR AOT and the full
Linux, Android and OHOS verification matrix were outside this run.
