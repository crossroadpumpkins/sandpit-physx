# Sand Pit

An interactive sand pit for Windows: a few thousand rigid grains in a walled tray
that you can orbit around, scoop up with the mouse, and throw back down.

>[!NOTE]
>Images and GIFs coming soon.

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

Requires Visual Studio 2022 (v143, C++20) and a local build of
[PhysX](https://github.com/NVIDIA-Omniverse/PhysX).

**1. Build PhysX.** Clone it, then from its `physx` folder run
`generate_projects.bat` and pick a `vc17win64` preset, which produces the
`win.x86_64.vc143.md` binaries this project links against. Build the `release`
configuration of the generated solution (`checked` also works and keeps PhysX's
asserts on, at a noticeable cost in speed).

**2. Point this project at it.** Copy `PhysXProject1/PhysX.props.example` to
`PhysXProject1/PhysX.props` and edit it:

```xml
<PhysXRoot>C:\path\to\PhysX\physx</PhysXRoot>
<PhysXConfig>release</PhysXConfig>
```

`PhysX.props` is git-ignored, so your local path is never committed. If you would
rather not keep a file around, set a `PHYSX_ROOT` environment variable instead and
skip this step. Get either wrong and the build stops with a message saying so,
rather than a wall of linker errors.

**3. Build.** Open `PhysXProject1.slnx` and build `Release|x64`, or from a shell:

```
msbuild PhysXProject1\PhysXProject1.vcxproj -p:Configuration=Release -p:Platform=x64 -m
```

The executable lands in `PhysXProject1\x64\Release\`, and a post-build step
copies the PhysX DLLs next to it. Running it elsewhere needs those DLLs in the
same folder plus the
[Visual C++ 2015-2022 x64 redistributable](https://aka.ms/vs/17/release/vc_redist.x64.exe).

>[!NOTE]
>If you have Visual Studio 2026 (v18), having Visual Studio 2022's Toolset is sufficient.

## License

MIT — see [LICENSE.txt](LICENSE.txt). This covers the code in this repository.

### Third-party

This project links against [NVIDIA PhysX](https://github.com/NVIDIA-Omniverse/PhysX),
which is licensed under the BSD 3-Clause License, Copyright (c) 2008-2025 NVIDIA
Corporation. Binary distributions of this project include the PhysX runtime DLLs
(`PhysX_64.dll`, `PhysXCommon_64.dll`, `PhysXFoundation_64.dll`,
`PhysXCooking_64.dll` and `PVDRuntime_64.dll`); the BSD 3-Clause terms require
NVIDIA's copyright notice and disclaimer to accompany them, so include
[PhysX's LICENSE.md](https://github.com/NVIDIA-Omniverse/PhysX/blob/main/LICENSE.md)
alongside any build you hand out.
