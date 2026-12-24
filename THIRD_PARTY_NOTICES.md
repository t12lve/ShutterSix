# Third-Party Notices & Attributions

ShutterSix is a fork of **ViceCam** (`PEVsufferer/ViceCam`, GPL-3.0-or-later) and integrates
standalone components, headers, and SDK interfaces from the following open-source projects:

---

## 0. ViceCam (`PEVsufferer/ViceCam`) — Upstream Base

ShutterSix is forked from ViceCam v1.2.1 (commit `bd33776`), licensed under the GNU General Public
License v3.0 or later. See [`LICENSE`](LICENSE) for the full GPLv3 text.

```text
Copyright (C) 2026 PEVsufferer
License: GNU General Public License v3.0 or later (GPL-3.0-or-later)
Source: https://github.com/PEVsufferer/ViceCam
```

---

## 1. VISE (`letilav0/VISE`)

Used for the standalone native bridge: native-handler discovery (`.pdata` stub extraction),
native invocation trampoline (SEH fault-report boundary), script-thread scheduler/hook, ped and object creation
(`src/rage/ped_spawn.{h,cpp}`, adapted from `core/src/ped_spawn.cpp` and `core/src/core_dll.cpp`), and
vendored SDK headers in `third_party/vise/` and `src/rage/`.

```text
MIT License

Copyright (c) 2026 letilav0

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY AND
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

## 2. vi-spectator-cam (`CaullenOmdahl/vi-spectator-cam`)

Used for the scripted-camera lifecycle (`Freecam::begin` / `update` / `end`), Z-up flight basis &
exponential velocity damping, player freeze/unfreeze safety, streaming focus follow, and the
teleportation design.

```text
MIT License

Copyright (c) 2026 CaullenOmdahl

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY AND
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

## 3. Dear ImGui (`ocornut/imgui`)

Used for the in-game DirectX 12 overlay, Rangefinder drawer, and telemetry strip.

```text
The MIT License (MIT)

Copyright (c) 2014-2025 Omar Cornut

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY AND
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

## 4. MinHook (`TsudaKageyu/minhook`)

Used for x64 user-mode DXGI/D3D12 vtable and input hook detours.

```text
MinHook - The Minimalistic API Hooking Library for x64/x86
Copyright (C) 2009-2017 Tsuda Kageyu.
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:

 1. Redistributions of source code must retain the above copyright
    notice, this list of conditions and the following disclaimer.
 2. Redistributions in binary form must reproduce the above copyright
    notice, this list of conditions and the following disclaimer in the
    documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

---

## 5. ReShade Add-on API (`crosire/reshade`, `v6.8.0`) & Runtime (`v6.9.1`)

Vendored headers in `third_party/reshade/` (`v6.8.0`, ABI 20) are used for compiling
`ShutterSix_Pipe.addon64`. The optional bundled runtime in `third_party/reshade_runtime/`
(`ReShade64.dll` `6.9.1.2251` with Add-on Support, plus `ReShade.fxh` and `ReShadeUI.fxh` from
`crosire/reshade-shaders`) is redistributed unchanged under the BSD-3-Clause license below.

```text
Copyright (c) 2014 Patrick Mours
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from
   this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

---

## 6. tinyexr (`syoyo/tinyexr`, `v1.0.13`) & miniz

Vendored in `third_party/tinyexr/`. Used for 16-bit/32-bit OpenEXR image output.

```text
tinyexr - BSD 3-Clause License
Copyright (c) 2014 - Present, Syoyo Fujita and many contributors.
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:
    * Redistributions of source code must retain the above copyright
      notice, this list of conditions and the following disclaimer.
    * Redistributions in binary form must reproduce the above copyright
      notice, this list of conditions and the following disclaimer in the
      documentation and/or other materials provided with the distribution.
    * Neither the name of the Syoyo Fujita nor the
      names of its contributors may be used to endorse or promote products
      derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL <COPYRIGHT HOLDER> BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

miniz - MIT License
Copyright 2013-2014 RAD Game Tools and Valve Software
Copyright 2010-2014 Rich Geldreich and Tenacious Software LLC
```

---

## 7. stb_image_write (`nothings/stb`)

Vendored in `third_party/stb/` (commit `6b5799bae8a1fe3792691ef4b72ae26434c3e799`).
Dual-licensed under the MIT License or Public Domain (Unlicense).

```text
Copyright (c) 2017 Sean Barrett
Licensed under the MIT License or Public Domain (https://github.com/nothings/stb).
```

---

## 8. nlohmann/json (`nlohmann/json`, `v3.12.0`)

Vendored in `third_party/nlohmann/json.hpp`. Used for metadata sidecars, presets, and camera paths.

```text
MIT License

Copyright (c) 2013-2025 Niels Lohmann

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY AND
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

## 9. DLSS 5 Neural Rendering Community References & Preset Inspirations

ShutterSix's clean-room DLSS 5 Neural Rendering Filter Studio (`src/optics/dlss_nr_presets.h`,
`src/pipe/pipe_dlss_nr.cpp`) implements its own `_nvngx.dll` parameter and multi-pass D3D12
ping-pong orchestration, inspired by parameter research and virtual-photography presets
pioneered by the following community projects (no code copied; credited with gratitude):

- **`ghostinthecamera/GITC-Uplift`** — Multi-pass DLSS 5 virtual photography workflow and
  *Keep Faces* portrait tuning inspiration.
- **`wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass`** & **`Dagherbou/OptiScaler_DLSSNR`** —
  1–3 pass NGX chaining concepts, `DLSSNR.Style` (`Standard` / `Natural` / `Cinematic`),
  and *Cinematic Clean* / *Photoreal 2-Pass* tuning ratios.
- **`janblade/OptiScaler-F5-DLSSNR-Multipass`** — 3-pass editorial refinement concepts.
- **`zmodelerlover/OpenNR-ReShade`** — *Natural Faithful* local structure / local tone
  balancing for ReShade workflows.
- **`skuza-oss/vodka`** — Runtime DLSS 5 Neural Rendering host for GTA VI PC.

---

## 10. Names of game files

`src/world/pose_catalog.h` and `src/world/ped_catalog.h` hold names of the game's own scenarios, facial clips and ped
models. ShutterSix computes the hashes itself and tried each name in game. No game file is included. The names were found in:

- **Kerosene** (`ACDevkit/Kerosene`, MIT, Copyright (c) 2026 ACDevkit and the Kerosene contributors): ped model names.
  Source: https://github.com/ACDevkit/Kerosene
- **Florinida Research Library** (`ItsMK1/florinida-research-library`, GPL-3.0-or-later for its original material, with the
  notices of its own sources): facial clip names. Source: https://github.com/ItsMK1/florinida-research-library
- **gta6-runtime-hashes** (`shyncf-source/gta6-runtime-hashes`, no licence stated): 28 scenario names, cited as the place
  where they were found. Source: https://github.com/shyncf-source/gta6-runtime-hashes
