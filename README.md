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

## Installing (Players)

- **Recommended (1-Click):** Open [Blacksmith](https://github.com/frumplethrall/Blacksmith) → **03 PATRONS** → install **`vk.patron`**, **`dxvk.patron`** (provides `dxgi.dll`), and **`vkd3d.patron`**.
- **Manual:** Download `vkd3d.patron.zip` from [Releases](https://github.com/frumplethrall/Blacksmith.vkd3d.patron/releases), unzip `vkd3d.patron`, and drop it into `~/Library/Application Support/Blacksmith/Patrons/`.

---

## Building, Auditing & Testing (Developers)

Built strictly against an installed **[Blacksmith SDK](https://github.com/frumplethrall/Blacksmith.sdk)** (`BLACKSMITH_SDK`, default `~/Library/Application Support/Blacksmith/SDK`):

```sh
make               # build self-contained build/vkd3d.patron (+ Wine PE d3d12.dll)
make audit         # verify MH_BUNDLE, nested Frameworks/libvkd3d_native.dylib, and deep codesign
make test          # run Patron capability, session, authority, and loader tests
make test-d3d12    # run headless D3D12 device, copy, swapchain, and DXIL pixel-readback GPU tests
make test-rpc      # run Guest RPC bridge verification tests
make test-window   # open a live Blacksmith window and render 30 D3D12 DXIL frames
make release       # stage verified Release Build/Patrons/vkd3d.patron
make install       # install into ~/Library/Application Support/Blacksmith/Patrons/
```

---

## Valid Source & Releases

Ships a verified `blacksmith-source.json` (`kind = "patron"`) stamped with live SHA-256 checksums on every GitHub Release for one-click updates in Blacksmith.
