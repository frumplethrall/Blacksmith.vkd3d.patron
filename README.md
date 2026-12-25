# Blacksmith VKD3D-Proton Patron (`frumplethrall/Blacksmith.vkd3d.patron`)

The **VKD3D-Proton Patron (`vkd3d.patron`)** runs **Direct3D 12** Windows games on Apple Silicon by wrapping a native macOS arm64 build of **vkd3d-proton 3.2.0** directly over `vk.patron`'s borrowed Vulkan 1.4 bridge — bundled with an ARM64EC/x64 `d3d12.dll` Guest RPC bridge and zero external MoltenVK or `libvulkan`.

- **Patron Version:** `0.2.0.0` (Minimum Blacksmith SDK: `0.4.4.0`, `sdk_abi = 1`)
- **Provides:** `driver.d3d12`, `guest.rpc.d3d12` (`BS_CAP_PRIO_BUILTIN`, cleanly overridable by a future native D3D12 Patron)
- **Requires:** `driver.vk` ([Blacksmith.vk.patron](https://github.com/frumplethrall/Blacksmith.vk.patron))
- **Bundled Wine Payload:** `arm64ec/d3d12.dll`, `x64/d3d12.dll` (`wine_override = native`)
- **Category:** Graphics Driver *(Recommended)*

---

## How `vkd3d.patron` Works

```mermaid
flowchart LR
    GAME["Windows Direct3D 12 Game\n(64-bit x64 / ARM64EC)"]
    DLL["Bundled d3d12.dll\n(Wine Guest RPC Bridge)"]
    ING["Shopkeep Ingress\n(guest.rpc.d3d12)"]
    PAT["vkd3d.patron (MH_BUNDLE)\n+ Frameworks/libvkd3d_native.dylib (vkd3d-proton 3.2.0)"]
    VKP["vk.patron (driver.vk)\nBorrowed Khronos Vulkan 1.4 -> Metal 4"]

    GAME --> DLL
    DLL --> ING
    ING --> PAT
    PAT -->|"Borrowed Vulkan Bridge"| VKP
```

### Self-Contained Apple Bundle Layout
```text
vkd3d.patron/
  Contents/
    Info.plist
    MacOS/vkd3d                         # Pure-C23 MH_BUNDLE (1 export, 0 frameworks, 0 globals)
    Frameworks/libvkd3d_native.dylib    # Quarantined vkd3d-proton 3.2.0 arm64 backend (1 export)
    Resources/
      manifest.conf                     # Static zero-dlopen metadata & Wine staging rules
      wine/arm64ec/d3d12.dll            # Native ARM64EC Wine PE bridge
      wine/x64/d3d12.dll                # x64 Wine PE bridge
```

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
