# Blacksmith VKD3D-Proton Patron (`frumplethrall/Blacksmith.vkd3d.patron`)

[![Latest Release](https://img.shields.io/github/v/release/frumplethrall/Blacksmith.vkd3d.patron?display_name=tag&label=Release)](https://github.com/frumplethrall/Blacksmith.vkd3d.patron/releases/latest)

**Blacksmith VKD3D-Proton Patron (`vkd3d.patron`)** runs Direct3D 12 Windows titles on Apple Silicon by hosting a native macOS arm64 build of **VKD3D-Proton** directly over [Blacksmith's Vulkan 1.4 Patron](https://github.com/frumplethrall/Blacksmith.vk.patron)—bundled with an ARM64EC and x64 `d3d12.dll` guest bridge and zero MoltenVK or external Vulkan loader.

Because `vkd3d.patron` registers Direct3D 12 through Blacksmith's capability system, it remains cleanly replaceable by a future native Direct3D 12 Patron without changing game prefixes or the core engine.

- **Capabilities Provided:** `driver.d3d12`, `guest.rpc.d3d12`
- **Requires:** `driver.vk` ([Blacksmith.vk.patron](https://github.com/frumplethrall/Blacksmith.vk.patron))
- **License:** [MIT License](LICENSE) for Patron host/bridge code; **LGPL-2.1-or-later** for `vkd3d-proton` patches and `Frameworks/libvkd3d_native.dylib` (see [Licensing](#licensing))

---

## How It Works

```mermaid
flowchart LR
    Game["Windows Direct3D 12 Game\n(64-bit x64 / ARM64EC)"]
    DLL["Bundled d3d12.dll\n(Wine Guest RPC Bridge)"]
    Ing["Shopkeep Ingress\n(Guest Direct3D 12 Channel)"]
    Pat["vkd3d.patron (MH_BUNDLE)\nIsolated Native VKD3D-Proton Backend"]
    VKP["vk.patron (driver.vk)\nShared Vulkan 1.4 → Metal 4"]

    Game --> DLL
    DLL --> Ing
    Ing --> Pat
    Pat -->|"Shared Vulkan Bridge"| VKP
```

- **Guest Bridge (`d3d12.dll`):** Stages native ARM64EC and x64 `d3d12.dll` shims into the Wine prefix at launch and streams Direct3D 12 commands over Blacksmith's guest RPC channel, unwinding cleanly on exit.
- **Quarantined Native Backend:** Keeps the upstream VKD3D-Proton arm64 dynamic library isolated inside the `.patron` bundle behind a single internal boundary so the Patron host remains clean C23 with zero external framework dependencies.
- **Shared Vulkan Timeline:** Borrows `vk.patron`'s active Vulkan 1.4 device and swapchain directly rather than booting a second graphics stack.

---

## Installation & Build

- **Blacksmith App:** Install `vk.patron`, `dxvk.patron` (for `dxgi.dll`), and `vkd3d.patron` from the **Patrons** tab in [Blacksmith.app](https://github.com/frumplethrall/Blacksmith). Blacksmith verifies every archive against [`blacksmith-source.json`](blacksmith-source.json) before installing into `~/Library/Application Support/Blacksmith/Patrons/`.
- **Building from Source:** Requires Apple Silicon macOS, an installed [Blacksmith SDK](https://github.com/frumplethrall/Blacksmith.sdk), and `llvm-mingw` for the guest `d3d12.dll` bridges:
  ```sh
  make                     # Build self-contained vkd3d.patron (+ Wine PE d3d12.dll)
  make audit               # Verify bundle layout, isolated backend, manifest, and codesign
  make test                # Run Patron capability, session, authority, and loader tests
  make test-d3d12          # Run headless Direct3D 12 device, copy, swapchain, and DXIL GPU tests
  make test-rpc            # Run Guest RPC bridge verification tests
  make test-wine-headless  # Run end-to-end headless Wine Direct3D 12 verification
  make install             # Install into ~/Library/Application Support/Blacksmith/Patrons/
  ```

---

## Licensing

- **Blacksmith VKD3D-Proton Patron (`frumplethrall/Blacksmith.vkd3d.patron`):** [MIT License](LICENSE) — covers the Patron host wrapper, Guest RPC bridge, manifests, and build tooling.
- **VKD3D-Proton Patches & Isolated Native Backend (`Frameworks/libvkd3d_native.dylib`, `native/vkd3d-proton-*.patch`, `patches/vkd3d-proton-*.patch`):** Built from [HansKristian-Work/vkd3d-proton](https://github.com/HansKristian-Work/vkd3d-proton) and licensed under the **GNU Lesser General Public License v2.1 or later (LGPL-2.1-or-later)** (see [VKD3D_PROTON_COPYING.txt](VKD3D_PROTON_COPYING.txt); the complete verbatim LGPL-2.1 text is bundled inside `vkd3d.patron/Contents/Resources/licenses/`). Because `libvkd3d_native.dylib` is dynamically loaded by `vkd3d.patron`, users may rebuild and replace it from upstream `vkd3d-proton` source using the public patches in this repository.
- **Upstream `dxil-spirv` Shader Compiler (bundled inside `libvkd3d_native.dylib`):** MIT License (see [DXIL_SPIRV_LICENSE.txt](DXIL_SPIRV_LICENSE.txt)).
