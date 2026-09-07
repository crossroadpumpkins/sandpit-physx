# Sand Pit

An interactive sand pit for Windows: a few thousand rigid grains in a walled tray
that you can orbit around, scoop up with the mouse, and throw back down.

>[!NOTE]
>Images and GIFs to come soon.

Every grain is a real rigid body simulated by
[NVIDIA PhysX](https://github.com/NVIDIA-Omniverse/PhysX) and drawn by a small
[Direct3D 11](https://learn.microsoft.com/en-us/windows/win32/direct3d11/atoc-dx-graphics-direct3d-11)
renderer on a plain Win32 window — no engine, no framework in between. Grains are
boxes rather than spheres so the pile interlocks and holds an angle of repose
instead of flowing like marbles.

## Controls & Performance handling (Available and bindable in Options)

| Input | Action |
| --- | --- |
| Left mouse | Scoop the grains under the cursor and drag them |
| Space (while holding) | Fling the held grains along the cursor's motion |
| Right mouse | Orbit |
| Middle mouse | Pan |
| Wheel | Zoom — Ctrl + wheel resizes the brush |
| R | Drop the sand back into its starting formation |
| Esc | Quit |

| Scaling | Grain Scales / Density | Performance |
| --- | --- | --- |
| Low | 6cm / 650 | Lowest count and higher scale, prefered for lower-end machines |
| Medium | 4cm / 2200 | Default preference. Balance between cubes scale and density of cubes |
| High | 2.8cm / 6000 | Highest count and lower scale. Generally not recommended, I just added it for fun. |
## How it works

- **`SandWorld`** owns the PhysX scene: one dynamic box actor per grain, a shared
  shape between them, static slabs for the floor and walls, and a fixed 1/60 s
  timestep with an accumulator so the simulation is frame-rate independent.
- **`Renderer`** compiles its HLSL inline and draws every box — grains, walls and
  floor alike — in a single instanced draw call, through a waitable swap chain
  that keeps latency at one frame.
- **`main.cpp`** joins the two. Grabbing projects each grain to screen space,
  keeps those inside the brush disc within a depth band of the frontmost hit, and
  switches them to kinematic so they scoop through the pile; releasing hands them
  back to the solver with a smoothed release velocity.

## Building

Requires Visual Studio 2022 (v143, C++20) and a local build of PhysX. The project 
expects the `checked` x64 configuration built against the release CRT (`/MD`);
point `PhysXRoot` in `PhysXProject1.vcxproj` at your PhysX checkout:

```xml
<PhysXRoot>C:\path\to\PhysX\physx</PhysXRoot>
```

Then open `PhysXProject1.slnx` and build `Release|x64`. A post-build step copies
the PhysX DLLs next to the executable.

>[!NOTE] 
>If you have Visual Studio 2026 (v18), having Visual Studio 2022's Toolset is sufficient.

## License

MIT — see [LICENSE.txt](LICENSE.txt).
