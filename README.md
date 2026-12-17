# `vkd3d.patron` — VKD3D-Proton (D3D12 over Vulkan)

Independent Blacksmith Patron package (`MH_BUNDLE`) built strictly against the standalone Blacksmith SDK (zero Blacksmith source repository required).

- **Version:** `3.2.0`
- **Provides:** `driver.d3d12`
- **Requires:** `driver.vk`

## Build, Audit & Install

```sh
# Uses /Applications/Blacksmith/SDK by default (override with BLACKSMITH_SDK=...)
make
make audit
make test
make install   # installs into /Applications/Blacksmith/Patrons/
```
