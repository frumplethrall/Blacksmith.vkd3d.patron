# Standalone Blacksmith Patron: vkd3d.patron
# Builds strictly against an installed Blacksmith SDK (zero Blacksmith repo access).

BLACKSMITH_SDK      ?= $(HOME)/Library/Application Support/Blacksmith/SDK
PATRONS_INSTALL_DIR ?= $(HOME)/Library/Application Support/Blacksmith/Patrons
DESTDIR             ?=
RELEASE_DIR         ?= $(abspath $(CURDIR)/../..)/Release Build

_BS_SP              := $(subst ,, )
include $(subst $(_BS_SP),\$(_BS_SP),$(BLACKSMITH_SDK))/share/blacksmith-sdk.mk

PATRON_NAME     := vkd3d
PATRON_TITLE    := VKD3D-Proton (D3D12 over Vulkan)
PATRON_VERSION  := 0.2.0.1
VKD3D_UPSTREAM_VER := 3.2.0
PATRON_PROVIDES := driver.d3d12,guest.rpc.d3d12
PATRON_REQUIRES := driver.vk
VK_PATRON      ?= ../vk.patron/build/vk.patron
DXVK_PATRON    ?= ../dxvk.patron/build/dxvk.patron
GDI_PATRON     ?= ../gdi.patron/build/gdi.patron
DISPLAY_PATRON ?= ../display.patron/build/display.patron
VULKAN_SDK_ROOT ?= $(firstword $(wildcard $(HOME)/VulkanSDK/*/macOS /usr/local))
VK_ICD_INC := -I$(VULKAN_SDK_ROOT)/include
VKD3D_UPSTREAM_SRC ?= ../../deps/vkd3d-proton-3.2
VKD3D_WIDL_BIN     ?= ../../deps/wine-11.23/bin
DXC                ?= /usr/local/bin/dxc

BUILD      := build
OBJ        := $(BUILD)/obj
GEN        := $(BUILD)/gen
BUNDLE        := $(BUILD)/$(PATRON_NAME).patron
BUNDLE_BIN    := $(BUNDLE)/Contents/MacOS/$(PATRON_NAME)
BUNDLE_NATIVE := $(BUNDLE)/Contents/Frameworks/libvkd3d_native.dylib
TRI_VS_DXIL     := $(GEN)/d3d12_tri_vs_dxil.h
TRI_PS_DXIL     := $(GEN)/d3d12_tri_ps_dxil.h
S3D_VS_DXIL     := $(GEN)/d3d12_scene3d_vs_dxil.h
S3D_PS_DXIL     := $(GEN)/d3d12_scene3d_ps_dxil.h
COMP_CS_DXIL    := $(GEN)/d3d12_compute_cs_dxil.h

VKD3D_MESON_DIR := $(BUILD)/vkd3d-proton
NATIVE_DIR      := $(BUILD)/runtime/vkd3d
NATIVE_DYLIB    := $(NATIVE_DIR)/libvkd3d_native.dylib
NATIVE_ARCHIVES := \
	$(VKD3D_MESON_DIR)/libs/vkd3d/libvkd3d-proton.a \
	$(VKD3D_MESON_DIR)/libs/vkd3d-shader/libvkd3d-shader.a \
	$(VKD3D_MESON_DIR)/libs/vkd3d-common/libvkd3d_common.a \
	$(VKD3D_MESON_DIR)/subprojects/dxil-spirv/libdxil-spirv.a \
	$(VKD3D_MESON_DIR)/subprojects/dxil-spirv/libdxbc_spv_module.a \
	$(VKD3D_MESON_DIR)/subprojects/dxil-spirv/subprojects/dxbc-spirv/libdxbc_spv.a

WINE_GEN_PE_C     := $(GEN)/vkd3d_wine_pe.c
WINE_GEN_PE_DEF   := $(GEN)/vkd3d_wine_pe.def
WINE_GEN_HOST_H   := $(GEN)/vkd3d_wine_host.h
WINE_GEN_HOST_C   := $(GEN)/vkd3d_wine_host.c
WINE_GEN_MANIFEST := $(GEN)/vkd3d_wine_manifest.conf
WINE_GEN_ALL      := $(WINE_GEN_PE_C) $(WINE_GEN_PE_DEF) $(WINE_GEN_HOST_H) $(WINE_GEN_HOST_C) $(WINE_GEN_MANIFEST)

WINE_PE_DIR       := wine/d3d12_pe
WINE_PE_SRCS      := $(WINE_PE_DIR)/d3d12_pe_exports.c $(WINE_PE_DIR)/d3d12_pe_device.c \
                     $(WINE_PE_DIR)/d3d12_pe_device_ext.c $(WINE_PE_DIR)/d3d12_pe_cmdlist.c \
                     $(WINE_PE_DIR)/d3d12_pe_display.c $(WINE_PE_DIR)/d3d12_pe_swapchain.c
WINE_PE_DEF       := $(WINE_PE_DIR)/d3d12.def
WINE_PE_EC_OBJS   := $(OBJ)/pe_ec_vkd3d_wine_pe.o $(OBJ)/pe_ec_bs_wine_bridge.o \
                     $(patsubst $(WINE_PE_DIR)/%.c,$(OBJ)/pe_ec_%.o,$(WINE_PE_SRCS))
WINE_PE_X64_OBJS  := $(OBJ)/pe_x64_vkd3d_wine_pe.o $(OBJ)/pe_x64_bs_wine_bridge.o \
                     $(patsubst $(WINE_PE_DIR)/%.c,$(OBJ)/pe_x64_%.o,$(WINE_PE_SRCS))
WINE_EC_DLL       := $(BUILD)/wine/arm64ec/d3d12.dll
WINE_X64_DLL      := $(BUILD)/wine/x64/d3d12.dll
WINE_PE_DLLS      := $(if $(BS_PE_EC_CC),$(WINE_EC_DLL)) $(if $(BS_PE_X64_CC),$(WINE_X64_DLL))

C_SRCS        := src/p_vkd3d_session.c src/p_vkd3d_loader.c src/p_vkd3d_core.c
OBJS          := $(patsubst src/%.c,$(OBJ)/%.o,$(C_SRCS)) $(OBJ)/vkd3d_wine_host.o
ENTRY_OBJ     := $(OBJ)/p_entry_$(PATRON_NAME).o
LOCAL_INC     := -Iinclude -Isrc -I$(GEN)

.PHONY: all audit native audit-native wine-pe test test-d3d12 test-rpc test-wine-headless test-wine-window run-wine-window test-window run-window install release clean

all: $(BUNDLE_NATIVE)

$(OBJ) $(BUILD) $(GEN):
	@mkdir -p $@

$(TRI_VS_DXIL): tests/shaders/d3d12_triangle.hlsl | $(GEN)
	$(DXC) -T vs_6_0 -E vs_main -Vn g_d3d12_tri_vs_dxil -Fh $@ $<

$(TRI_PS_DXIL): tests/shaders/d3d12_triangle.hlsl | $(GEN)
	$(DXC) -T ps_6_0 -E ps_main -Vn g_d3d12_tri_ps_dxil -Fh $@ $<

$(S3D_VS_DXIL): tests/shaders/d3d12_scene3d.hlsl | $(GEN)
	$(DXC) -T vs_6_0 -E vs_main -Vn g_d3d12_scene3d_vs_dxil -Fh $@ $<

$(S3D_PS_DXIL): tests/shaders/d3d12_scene3d.hlsl | $(GEN)
	$(DXC) -T ps_6_0 -E ps_main -Vn g_d3d12_scene3d_ps_dxil -Fh $@ $<

$(COMP_CS_DXIL): tests/shaders/d3d12_compute.hlsl | $(GEN)
	$(DXC) -T cs_6_0 -E cs_main -Vn g_d3d12_compute_cs_dxil -Fh $@ $<

$(WINE_GEN_ALL): wine_bridge.conf | $(GEN)
	"$(BS_SDK_WINEGEN)" wine_bridge.conf --out-dir $(GEN)

$(OBJ)/%.o: src/%.c $(WINE_GEN_HOST_H) | $(OBJ)
	$(BS_CC) $(BS_PATRON_CFLAGS) $(LOCAL_INC) -DP_PATRON_VERSION_STR='"$(PATRON_VERSION)"' -MMD -MP -c $< -o $@

$(OBJ)/vkd3d_wine_host.o: $(WINE_GEN_HOST_C) $(WINE_GEN_HOST_H) | $(OBJ)
	$(BS_CC) $(BS_PATRON_CFLAGS) $(LOCAL_INC) -c $< -o $@

$(ENTRY_OBJ): $(BS_SDK_ENTRY_C_MK) | $(OBJ)
	$(BS_CC) $(BS_PATRON_CFLAGS) -DBS_PATRON_ENTRY_FN=p_$(PATRON_NAME)_get_contract_v1 \
		-DBS_PATRON_META_STEM='"$(PATRON_NAME)"' -DBS_PATRON_META_TITLE='"$(PATRON_TITLE)"' \
		-c "$<" -o $@

$(OBJ)/pe_ec_vkd3d_wine_pe.o: $(WINE_GEN_PE_C) include/p_vkd3d_rpc_pe.h | $(OBJ)
	"$(BS_PE_EC_CC)" $(BS_PE_CFLAGS) -include include/p_vkd3d_rpc_pe.h -c "$<" -o $@

$(OBJ)/pe_ec_bs_wine_bridge.o: $(BS_SDK_WINE_BRIDGE_C_MK) | $(OBJ)
	"$(BS_PE_EC_CC)" $(BS_PE_CFLAGS) -c "$<" -o $@

$(OBJ)/pe_ec_%.o: $(WINE_PE_DIR)/%.c $(WINE_PE_DIR)/d3d12_pe_internal.h include/p_vkd3d_rpc_pe.h include/p_vkd3d_rpc_pod.h | $(OBJ)
	"$(BS_PE_EC_CC)" $(BS_PE_CFLAGS) -Iinclude -I$(WINE_PE_DIR) -c $< -o $@

$(WINE_EC_DLL): $(WINE_PE_EC_OBJS) $(WINE_PE_DEF) | $(BUILD)
	@mkdir -p $(dir $@)
	"$(BS_PE_EC_CC)" $(BS_PE_EC_LDFLAGS) $(WINE_PE_EC_OBJS) $(WINE_PE_DEF) -o $@

$(OBJ)/pe_x64_vkd3d_wine_pe.o: $(WINE_GEN_PE_C) include/p_vkd3d_rpc_pe.h | $(OBJ)
	"$(BS_PE_X64_CC)" $(BS_PE_CFLAGS) -include include/p_vkd3d_rpc_pe.h -c $< -o $@

$(OBJ)/pe_x64_bs_wine_bridge.o: $(BS_SDK_WINE_BRIDGE_C_MK) | $(OBJ)
	"$(BS_PE_X64_CC)" $(BS_PE_CFLAGS) -c "$<" -o $@

$(OBJ)/pe_x64_%.o: $(WINE_PE_DIR)/%.c $(WINE_PE_DIR)/d3d12_pe_internal.h include/p_vkd3d_rpc_pe.h include/p_vkd3d_rpc_pod.h | $(OBJ)
	"$(BS_PE_X64_CC)" $(BS_PE_CFLAGS) -Iinclude -I$(WINE_PE_DIR) -c $< -o $@

$(WINE_X64_DLL): $(WINE_PE_X64_OBJS) $(WINE_PE_DEF) | $(BUILD)
	@mkdir -p $(dir $@)
	"$(BS_PE_X64_CC)" $(BS_PE_X64_LDFLAGS) $(WINE_PE_X64_OBJS) $(WINE_PE_DEF) -o $@

wine-pe: $(WINE_PE_DLLS)

$(BUNDLE_BIN): $(OBJS) $(ENTRY_OBJ) $(BS_SDK_HOST_LIB_MK) $(WINE_PE_DLLS) $(WINE_GEN_MANIFEST) | $(BUILD)
	$(BS_CC) $(BS_PATRON_LDFLAGS) -o $(OBJ)/$(PATRON_NAME).bin $(OBJS) $(ENTRY_OBJ) "$(BS_SDK_HOST_LIB)"
	"$(BS_SDK_PACK)" --name "$(PATRON_NAME)" --bin "$(OBJ)/$(PATRON_NAME).bin" --out "$(BUNDLE)" \
		--title "$(PATRON_TITLE)" --version "$(PATRON_VERSION)" \
		--min-sdk "$(BS_PATRON_MIN_SDK)" \
		--provides "$(PATRON_PROVIDES)" --requires "$(PATRON_REQUIRES)" \
		$(if $(WINE_PE_DLLS),--wine-dir "$(BUILD)/wine" --wine-conf "$(WINE_GEN_MANIFEST)")
	@rm -f "$(OBJ)/$(PATRON_NAME).bin"

$(BUNDLE_NATIVE): $(BUNDLE_BIN) $(NATIVE_DYLIB) LICENSE VKD3D_PROTON_COPYING.txt DXIL_SPIRV_LICENSE.txt
	@mkdir -p "$(BUNDLE)/Contents/Frameworks" "$(BUNDLE)/Contents/Resources/licenses"
	@cp "$(NATIVE_DYLIB)" "$(BUNDLE_NATIVE)"
	@chmod 755 "$(BUNDLE_NATIVE)"
	@cp LICENSE "$(BUNDLE)/Contents/Resources/licenses/PATRON_MIT_LICENSE.txt"
	@cp VKD3D_PROTON_COPYING.txt "$(BUNDLE)/Contents/Resources/licenses/VKD3D_PROTON_COPYING.txt"
	@cp DXIL_SPIRV_LICENSE.txt "$(BUNDLE)/Contents/Resources/licenses/DXIL_SPIRV_LICENSE.txt"
	@if [ -f "$(VKD3D_UPSTREAM_SRC)/LICENSE" ]; then \
		cp "$(VKD3D_UPSTREAM_SRC)/LICENSE" "$(BUNDLE)/Contents/Resources/licenses/VKD3D_PROTON_LGPL21_LICENSE.txt"; \
	fi
	@codesign --force --sign - "$(BUNDLE_NATIVE)" >/dev/null 2>&1
	@codesign --force --sign - "$(BUNDLE)" >/dev/null 2>&1

audit: all
	@test -f $(BUNDLE_BIN) || { echo "[FAIL] missing $(BUNDLE_BIN)"; exit 1; }
	@test -f $(BUNDLE_NATIVE) || { echo "[FAIL] missing bundled $(BUNDLE_NATIVE)"; exit 1; }
	@test -f $(BUNDLE)/Contents/Info.plist || { echo "[FAIL] missing Info.plist"; exit 1; }
	@test -f $(BUNDLE)/Contents/Resources/manifest.conf || { echo "[FAIL] missing manifest.conf"; exit 1; }
	@grep -qx 'version = $(PATRON_VERSION)' $(BUNDLE)/Contents/Resources/manifest.conf || { echo "[FAIL] manifest version != $(PATRON_VERSION)"; exit 1; }
	@grep -qx 'min_sdk_version = $(BS_PATRON_MIN_SDK)' $(BUNDLE)/Contents/Resources/manifest.conf || { echo "[FAIL] manifest min_sdk_version != $(BS_PATRON_MIN_SDK)"; exit 1; }
	@[ "$$(plutil -extract BSFullVersion raw $(BUNDLE)/Contents/Info.plist 2>/dev/null)" = "$(PATRON_VERSION)" ] || { echo "[FAIL] Info.plist BSFullVersion != $(PATRON_VERSION)"; exit 1; }
	@bad_res=$$(find $(BUNDLE)/Contents/Resources -name '*.dylib' -o -name '*.so' || true); \
	  [ -z "$$bad_res" ] || { echo "[FAIL] TN2206 violation: Mach-O binary in Contents/Resources: $$bad_res"; exit 1; }
	@otool -hv $(BUNDLE_BIN) | grep -q 'BUNDLE' || { echo "[FAIL] $(BUNDLE_BIN) is not MH_BUNDLE"; exit 1; }
	@exp=$$(nm -gU $(BUNDLE_BIN) | awk '{print $$3}' | sort); \
	  [ "$$exp" = "_bs_forge_plugin_get_abi_v1" ] || { echo "[FAIL] bad exports: $$exp"; exit 1; }
	@bad_fw=$$(otool -L $(BUNDLE_BIN) | tail -n +2 | grep -E '/System/Library/Frameworks/' || true); \
	  [ -z "$$bad_fw" ] || { echo "[FAIL] forbidden Apple framework: $$bad_fw"; exit 1; }
	@bad_dep=$$(otool -L $(BUNDLE_BIN) | tail -n +2 | grep -vE '^[[:space:]]*(/usr/lib/|@rpath/|@loader_path/)' || true); \
	  [ -z "$$bad_dep" ] || { echo "[FAIL] unexpected dylib dep: $$bad_dep"; exit 1; }
	@otool -L $(BUNDLE_BIN) | tail -n +2 | awk '{print $$1}' | grep -qx '@rpath/blacksmith.bsmith' || { echo "[FAIL] missing @rpath/blacksmith.bsmith dep"; exit 1; }
	@bad_dylib=$$(otool -L $(BUNDLE_BIN) | tail -n +2 | awk '{print $$1}' | grep '\.dylib$$' | grep -vE '^(/System/|/usr/lib/)' || true); \
	  [ -z "$$bad_dylib" ] || { echo "[FAIL] legacy non-system .dylib dep (must use .bsmith): $$bad_dylib"; exit 1; }
	@if nm -u $(BUNDLE_BIN) | grep -E '_bs_(core|host|ingress|window|surface_window|anvil|tongs|cast|smelter)_|_core_(sync|resource|shader|cmd|polish|display)_'; then \
	  echo "[FAIL] forbidden direct Blacksmith internal symbol import!"; exit 1; \
	fi
	@if nm -m $(OBJS) $(ENTRY_OBJ) | grep -E '__DATA,__(data|bss|common)' | grep -v '__DATA,__const' | grep -v 'non-external ltmp'; then \
	  echo "[FAIL] Rule-6 mutable global detected!"; exit 1; \
	fi
	@nexp=$$(nm -gU $(BUNDLE_NATIVE) | awk '{print $$3}' | sort); \
	  [ "$$nexp" = "_bs_vkd3d_native_get_backend_v1" ] || { echo "[FAIL] bad bundled native exports: $$nexp"; exit 1; }
	@nbad_fw=$$(otool -L $(BUNDLE_NATIVE) | tail -n +2 | grep -E '/System/Library/Frameworks/' || true); \
	  [ -z "$$nbad_fw" ] || { echo "[FAIL] forbidden Apple framework in bundled native dylib: $$nbad_fw"; exit 1; }
	@nbad_vk=$$(otool -L $(BUNDLE_NATIVE) | tail -n +2 | grep -iE 'vulkan|moltenvk' || true); \
	  [ -z "$$nbad_vk" ] || { echo "[FAIL] forbidden external Vulkan/MoltenVK dep in bundled native dylib: $$nbad_vk"; exit 1; }
	@codesign --verify --strict $(BUNDLE_NATIVE) || { echo "[FAIL] codesign verify failed on $(BUNDLE_NATIVE)"; exit 1; }
	@codesign --verify --deep --strict $(BUNDLE) || { echo "[FAIL] codesign verify failed"; exit 1; }
	@test ! -f include/p_vkd3d_rpc_wire.h || { echo "[FAIL] legacy hand-rolled p_vkd3d_rpc_wire.h must not exist (use wine_bridge.conf + bs-patron-winegen)"; exit 1; }
	@if grep -qE '^[[:space:]]*static[[:space:]]+inline\b' include/p_vkd3d_contract.h include/p_vkd3d_rpc_pod.h include/p_vkd3d_rpc_pe.h $(WINE_GEN_HOST_H) $(WINE_PE_DIR)/d3d12_pe_internal.h; then \
	  echo "[FAIL] static inline forbidden in pure-C23 public/generated/PE headers"; exit 1; \
	fi
	@$(BS_CC) -arch arm64 -std=c23 -Wall -Wextra -Werror -fsyntax-only -x c include/p_vkd3d_rpc_pod.h || { echo "[FAIL] include/p_vkd3d_rpc_pod.h standalone C23 check failed"; exit 1; }
	@$(BS_CC) -arch arm64 -std=c23 -Wall -Wextra -Werror -fsyntax-only -x c include/p_vkd3d_rpc_pe.h || { echo "[FAIL] include/p_vkd3d_rpc_pe.h standalone C23 check failed"; exit 1; }
	@if [ -n "$(BS_PE_EC_CC)" ]; then \
	  test -f "$(BUNDLE)/Contents/Resources/wine/arm64ec/d3d12.dll" || { echo "[FAIL] missing bundled wine/arm64ec/d3d12.dll"; exit 1; }; \
	  ec_nm="$$(dirname "$(BS_PE_EC_CC)")/arm64ec-w64-mingw32-nm"; \
	  ec_obj="$$(dirname "$(BS_PE_EC_CC)")/llvm-readobj"; \
	  if [ -x "$$ec_nm" ]; then \
	    bad_crt=$$( "$$ec_nm" -u $(WINE_PE_EC_OBJS) | grep -E '\b(memcpy|memset|memmove|memcmp|malloc|calloc|realloc|free)\b' || true ); \
	    [ -z "$$bad_crt" ] || { echo "[FAIL] forbidden ARM64EC CRT memory/heap relocs: $$bad_crt"; exit 1; }; \
	  fi; \
	  if [ -x "$$ec_obj" ]; then \
	    "$$ec_obj" --coff-exports "$(BUNDLE)/Contents/Resources/wine/arm64ec/d3d12.dll" | awk '/Ordinal: 101$$/{ok101=1} ok101 && /Name: D3D12CreateDevice$$/{f101=1; ok101=0} /Ordinal: 102$$/{ok102=1} ok102 && /Name: D3D12GetDebugInterface$$/{f102=1; ok102=0} END{exit !(f101 && f102)}' || { echo "[FAIL] ARM64EC d3d12.dll missing official Windows ordinals @101 (D3D12CreateDevice) / @102 (D3D12GetDebugInterface)"; exit 1; }; \
	    if "$$ec_obj" --coff-imports "$(BUNDLE)/Contents/Resources/wine/arm64ec/d3d12.dll" | grep -iq 'Name:[[:space:]]*user32\.dll'; then \
	      echo "[FAIL] ARM64EC d3d12.dll must not statically import user32.dll"; exit 1; \
	    fi; \
	  fi; \
	fi
	@if [ -n "$(BS_PE_X64_CC)" ]; then \
	  test -f "$(BUNDLE)/Contents/Resources/wine/x64/d3d12.dll" || { echo "[FAIL] missing bundled wine/x64/d3d12.dll"; exit 1; }; \
	  if [ -n "$(BS_PE_EC_CC)" ] && [ -x "$$(dirname "$(BS_PE_EC_CC)")/llvm-readobj" ]; then \
	    "$$(dirname "$(BS_PE_EC_CC)")/llvm-readobj" --coff-exports "$(BUNDLE)/Contents/Resources/wine/x64/d3d12.dll" | awk '/Ordinal: 101$$/{ok101=1} ok101 && /Name: D3D12CreateDevice$$/{f101=1; ok101=0} /Ordinal: 102$$/{ok102=1} ok102 && /Name: D3D12GetDebugInterface$$/{f102=1; ok102=0} END{exit !(f101 && f102)}' || { echo "[FAIL] x64 d3d12.dll missing official Windows ordinals @101 (D3D12CreateDevice) / @102 (D3D12GetDebugInterface)"; exit 1; }; \
	    if "$$(dirname "$(BS_PE_EC_CC)")/llvm-readobj" --coff-imports "$(BUNDLE)/Contents/Resources/wine/x64/d3d12.dll" | grep -iq 'Name:[[:space:]]*user32\.dll'; then \
	      echo "[FAIL] x64 d3d12.dll must not statically import user32.dll"; exit 1; \
	    fi; \
	  fi; \
	fi
	@grep -qE '^provides[[:space:]]*=.*driver\.d3d12' $(BUNDLE)/Contents/Resources/manifest.conf || { echo "[FAIL] manifest missing driver.d3d12"; exit 1; }
	@grep -qE '^provides[[:space:]]*=.*guest\.rpc\.d3d12' $(BUNDLE)/Contents/Resources/manifest.conf || { echo "[FAIL] manifest missing guest.rpc.d3d12"; exit 1; }
	@if [ -n "$(WINE_PE_DLLS)" ]; then \
	  grep -qE '^wine_dlls[[:space:]]*=.*d3d12\.dll' $(BUNDLE)/Contents/Resources/manifest.conf || { echo "[FAIL] manifest missing wine_dlls = d3d12.dll"; exit 1; }; \
	  grep -qE '^wine_override[[:space:]]*=[[:space:]]*native' $(BUNDLE)/Contents/Resources/manifest.conf || { echo "[FAIL] manifest missing wine_override = native"; exit 1; }; \
	fi
	@python3 "$(BS_SDK_SOURCE_AUDIT)" --check-source blacksmith-source.json --patron-manifest "$(BUNDLE)/Contents/Resources/manifest.conf" --version-header "$(BS_SDK_INCDIR)/bs_abi_version.h"
	@echo "[PASS] $(PATRON_NAME).patron self-contained SDK audit clean (MH_BUNDLE + TN2206 Frameworks/libvkd3d_native.dylib + ARM64EC/x64 wine/d3d12.dll, 1+1 exports, 0 frameworks, 0 globals, 0 CRT relocs, source manifest & deep codesign OK)"

$(VKD3D_MESON_DIR)/build.ninja: $(VKD3D_UPSTREAM_SRC)/meson.build | $(BUILD)
	PATH="$$PATH:$(abspath $(VKD3D_WIDL_BIN))" meson setup "$(VKD3D_MESON_DIR)" "$(VKD3D_UPSTREAM_SRC)" \
		--buildtype=release -Denable_tests=false -Denable_extras=false -Denable_trace=false

$(NATIVE_ARCHIVES): $(VKD3D_MESON_DIR)/build.ninja
	ninja -C "$(VKD3D_MESON_DIR)" \
		libs/vkd3d/libvkd3d-proton.a \
		libs/vkd3d-shader/libvkd3d-shader.a \
		libs/vkd3d-common/libvkd3d_common.a \
		subprojects/dxil-spirv/libdxil-spirv.a \
		subprojects/dxil-spirv/libdxbc_spv_module.a \
		subprojects/dxil-spirv/subprojects/dxbc-spirv/libdxbc_spv.a

NATIVE_SRCS := native/bs_vkd3d_native.c native/bs_vkd3d_rpc.c native/bs_vkd3d_rpc_objs.c native/bs_vkd3d_rpc_cmd.c
NATIVE_OBJS := $(patsubst native/%.c,$(OBJ)/%.o,$(NATIVE_SRCS))

$(OBJ)/bs_vkd3d_%.o: native/bs_vkd3d_%.c native/bs_vkd3d_rpc_internal.h include/p_vkd3d_contract.h include/p_vkd3d_rpc_pod.h $(WINE_GEN_HOST_H) $(NATIVE_ARCHIVES) | $(OBJ)
	$(BS_CC) -arch arm64 -O2 -std=c11 -fPIC -fvisibility=hidden -Wall -Wextra -Werror \
		-Wno-unused-parameter -Iinclude -Inative -I$(GEN) -I"$(BS_SDK_INCDIR)" \
		-I$(VKD3D_UPSTREAM_SRC)/include -I$(VKD3D_UPSTREAM_SRC)/include/private \
		-I$(VKD3D_UPSTREAM_SRC)/khronos/Vulkan-Headers/include \
		-I$(VKD3D_UPSTREAM_SRC)/khronos/SPIRV-Headers/include \
		-I$(VKD3D_MESON_DIR)/libs/vkd3d-common/libvkd3d_common.a.p \
		-c $< -o $@

$(NATIVE_DYLIB): $(NATIVE_OBJS) $(NATIVE_ARCHIVES) native/bs_vkd3d_native.exp
	@mkdir -p "$(NATIVE_DIR)"
	$(BS_CXX) -arch arm64 -dynamiclib -Wl,-install_name,@rpath/libvkd3d_native.dylib \
		-Wl,-exported_symbols_list,native/bs_vkd3d_native.exp \
		-o $@ $(NATIVE_OBJS) $(NATIVE_ARCHIVES)
	@codesign --force --sign - $@ >/dev/null 2>&1

native: $(NATIVE_DYLIB)

audit-native: $(NATIVE_DYLIB)
	@test -f $(NATIVE_DYLIB) || { echo "[FAIL] missing $(NATIVE_DYLIB)"; exit 1; }
	@exp=$$(nm -gU $(NATIVE_DYLIB) | awk '{print $$3}' | sort); \
	  [ "$$exp" = "_bs_vkd3d_native_get_backend_v1" ] || { echo "[FAIL] bad native exports: $$exp"; exit 1; }
	@bad_fw=$$(otool -L $(NATIVE_DYLIB) | tail -n +2 | grep -E '/System/Library/Frameworks/' || true); \
	  [ -z "$$bad_fw" ] || { echo "[FAIL] forbidden Apple framework in native dylib: $$bad_fw"; exit 1; }
	@bad_vk=$$(otool -L $(NATIVE_DYLIB) | tail -n +2 | grep -iE 'vulkan|moltenvk' || true); \
	  [ -z "$$bad_vk" ] || { echo "[FAIL] forbidden external Vulkan/MoltenVK dep: $$bad_vk"; exit 1; }
	@codesign --verify --strict $(NATIVE_DYLIB) || { echo "[FAIL] codesign verify failed on $(NATIVE_DYLIB)"; exit 1; }
	@echo "[PASS] libvkd3d_native.dylib audit clean (1 export, 0 frameworks, 0 external Vulkan/MoltenVK, codesign OK)"

test: all
	$(BS_CC) $(BS_HOST_CFLAGS) -Iinclude $(VK_ICD_INC) tests/test_p_vkd3d_gpu.c $(BS_HOST_LDFLAGS) -o $(BUILD)/test_p_vkd3d_gpu
	@test -d "$(VK_PATRON)" || { echo "[SKIP] vk.patron not found at $(VK_PATRON)"; exit 0; }
	@mkdir -p $(BUILD)/test_patrons && rm -rf $(BUILD)/test_patrons/* && cp -R $(BUNDLE) "$(VK_PATRON)" $(BUILD)/test_patrons/
	BS_CORE_STRICT=1 MTL_DEBUG_LAYER=1 $(BUILD)/test_p_vkd3d_gpu $(BUNDLE) "$(VK_PATRON)" $(BUILD)/test_patrons

$(BUILD)/test_p_vkd3d_d3d12_gpu: tests/test_p_vkd3d_d3d12_gpu.c tests/test_d3d12_tri_fixture.h tests/test_d3d12_scene3d_fixture.h tests/test_d3d12_compute_indirect.h include/p_vkd3d_contract.h $(TRI_VS_DXIL) $(TRI_PS_DXIL) $(S3D_VS_DXIL) $(S3D_PS_DXIL) $(COMP_CS_DXIL) $(NATIVE_DYLIB) $(BS_SDK_HOST_LIB_MK) | $(BUILD)
	$(BS_CC) $(BS_HOST_CFLAGS) -Iinclude -Itests -I$(GEN) \
		-I$(VKD3D_UPSTREAM_SRC)/include \
		-I$(VKD3D_MESON_DIR)/libs/vkd3d-common/libvkd3d_common.a.p \
		tests/test_p_vkd3d_d3d12_gpu.c $(BS_HOST_LDFLAGS) -o $@

test-d3d12: all $(BUILD)/test_p_vkd3d_d3d12_gpu
	@test -d "$(VK_PATRON)" || { echo "[SKIP] vk.patron not found at $(VK_PATRON)"; exit 0; }
	BLACKSMITH_VKD3D_DIR="$(abspath $(BUNDLE)/Contents/Frameworks)" BS_CORE_STRICT=1 MTL_DEBUG_LAYER=1 VKD3D_DEBUG=warn VKD3D_SHADER_CACHE_PATH=0 $(BUILD)/test_p_vkd3d_d3d12_gpu $(BUNDLE) "$(VK_PATRON)"

$(OBJ)/test_vkd3d_wine_pe.o: $(WINE_GEN_PE_C) include/p_vkd3d_rpc_pe.h tests/pe_sim/bs_wine_patron_bridge.h | $(OBJ)
	$(BS_CC) $(BS_HOST_CFLAGS) -Itests/pe_sim -include include/p_vkd3d_rpc_pe.h -c $(WINE_GEN_PE_C) -o $@

$(BUILD)/test_p_vkd3d_rpc_gpu: tests/test_p_vkd3d_rpc_gpu.c tests/pe_sim/bs_wine_patron_sim.c tests/pe_sim/bs_wine_patron_bridge.h $(OBJ)/test_vkd3d_wine_pe.o include/p_vkd3d_rpc_pod.h include/p_vkd3d_rpc_pe.h $(WINE_GEN_HOST_H) $(TRI_VS_DXIL) $(TRI_PS_DXIL) $(COMP_CS_DXIL) $(BS_SDK_HOST_LIB_MK) | $(BUILD)
	$(BS_CC) $(BS_HOST_CFLAGS) -Itests/pe_sim -Iinclude -I$(GEN) tests/test_p_vkd3d_rpc_gpu.c tests/pe_sim/bs_wine_patron_sim.c $(OBJ)/test_vkd3d_wine_pe.o $(BS_HOST_LDFLAGS) -o $@

test-rpc: all $(BUILD)/test_p_vkd3d_rpc_gpu
	@test -d "$(VK_PATRON)" || { echo "[SKIP] vk.patron not found at $(VK_PATRON)"; exit 0; }
	BLACKSMITH_VKD3D_DIR="$(abspath $(BUNDLE)/Contents/Frameworks)" BS_CORE_STRICT=1 MTL_DEBUG_LAYER=1 VKD3D_DEBUG=warn VKD3D_SHADER_CACHE_PATH=0 $(BUILD)/test_p_vkd3d_rpc_gpu $(BUNDLE) "$(VK_PATRON)"

BLACKSMITH_RUNTIME  ?= $(HOME)/Library/Application Support/Blacksmith/Runtime
BLACKSMITH_WINE_APP ?= $(shell for p in "$(HOME)/Library/Application Support/Blacksmith/Runners/BlacksmithWINE.app" "$(abspath $(CURDIR)/../..)/BlacksmithWINE.app"; do [ -d "$$p" ] && { printf '%s' "$$p"; break; }; done)
WIN32_HEADLESS_EXE  := $(BUILD)/tests/test_d3d12_headless_x64.exe
WIN32_WINDOW_EXE    := $(BUILD)/tests/test_d3d12_window_x64.exe

$(WIN32_HEADLESS_EXE): tests/win32/test_d3d12_headless.c include/p_vkd3d_rpc_pod.h $(TRI_VS_DXIL) $(TRI_PS_DXIL) $(COMP_CS_DXIL) | $(BUILD)
	@mkdir -p $(dir $@)
	"$(BS_PE_X64_CC)" -O2 -std=c23 -Wall -Wextra -Werror -Iinclude -I$(GEN) $< -o $@

$(WIN32_WINDOW_EXE): tests/win32/test_d3d12_window.c include/p_vkd3d_rpc_pod.h $(TRI_VS_DXIL) $(TRI_PS_DXIL) | $(BUILD)
	@mkdir -p $(dir $@)
	"$(BS_PE_X64_CC)" -O2 -std=c23 -Wall -Wextra -Werror -I"$(BS_SDK_INCDIR)" -Iinclude -I$(GEN) $< -lgdi32 -luser32 -o $@

test-wine-headless: all $(WIN32_HEADLESS_EXE)
	@test -d "$(VK_PATRON)" || { echo "[SKIP] vk.patron not found at $(VK_PATRON)"; exit 0; }
	@test -x "$(BLACKSMITH_RUNTIME)/bin/bs_shopkeep_runner" || { echo "[SKIP] bs_shopkeep_runner not found"; exit 0; }
	@mkdir -p $(BUILD)/test_patrons $(BUILD)/wine_compat && rm -rf $(BUILD)/test_patrons/* && cp -R $(BUNDLE) "$(VK_PATRON)" $(BUILD)/test_patrons/
	STEAM_COMPAT_DATA_PATH="$(abspath $(BUILD)/wine_compat)" \
	BLACKSMITH_WINE_APP="$(BLACKSMITH_WINE_APP)" \
	BLACKSMITH_PATRONS_DIR="$(abspath $(BUILD)/test_patrons)" \
	BLACKSMITH_HEADLESS=1 \
	BS_CORE_STRICT=1 MTL_DEBUG_LAYER=1 VKD3D_DEBUG=warn VKD3D_SHADER_CACHE_PATH=0 \
	"$(BLACKSMITH_RUNTIME)/bin/bs_shopkeep_runner" \
		--no-app-bundle --direct-wine --no-ui-prompt --ignore-missing-patrons \
		--build-dir "$(BLACKSMITH_RUNTIME)/bin" \
		--drv-dir "$(BLACKSMITH_RUNTIME)/bin/drv" \
		--shelves-dir "$(BLACKSMITH_RUNTIME)/Shelves" \
		--patrons-dir "$(abspath $(BUILD)/test_patrons)" \
		waitforexitandrun "$(abspath $(WIN32_HEADLESS_EXE))"

test-wine-window: all $(WIN32_WINDOW_EXE)
	@test -d "$(VK_PATRON)" || { echo "[SKIP] vk.patron not found at $(VK_PATRON)"; exit 0; }
	@test -d "$(DXVK_PATRON)" || { echo "[SKIP] dxvk.patron not found at $(DXVK_PATRON) (provides dxgi.dll)"; exit 0; }
	@test -x "$(BLACKSMITH_RUNTIME)/bin/bs_shopkeep_runner" || { echo "[SKIP] bs_shopkeep_runner not found"; exit 0; }
	@rm -rf $(BUILD)/test_patrons && mkdir -p $(BUILD)/test_patrons $(BUILD)/wine_compat
	@cp -R $(BUNDLE) "$(VK_PATRON)" "$(DXVK_PATRON)" $(BUILD)/test_patrons/
	@if [ -d "$(GDI_PATRON)" ]; then cp -R "$(GDI_PATRON)" $(BUILD)/test_patrons/; fi
	@if [ -d "$(DISPLAY_PATRON)" ]; then cp -R "$(DISPLAY_PATRON)" $(BUILD)/test_patrons/; fi
	STEAM_COMPAT_DATA_PATH="$(abspath $(BUILD)/wine_compat)" \
	BLACKSMITH_WINE_APP="$(BLACKSMITH_WINE_APP)" \
	BLACKSMITH_PATRONS_DIR="$(abspath $(BUILD)/test_patrons)" \
	BS_CORE_STRICT=1 MTL_DEBUG_LAYER=1 VKD3D_DEBUG=warn VKD3D_SHADER_CACHE_PATH=0 \
	"$(BLACKSMITH_RUNTIME)/bin/bs_shopkeep_runner" \
		--no-app-bundle --direct-wine --no-ui-prompt --ignore-missing-patrons \
		--build-dir "$(BLACKSMITH_RUNTIME)/bin" \
		--drv-dir "$(BLACKSMITH_RUNTIME)/bin/drv" \
		--shelves-dir "$(BLACKSMITH_RUNTIME)/Shelves" \
		--patrons-dir "$(abspath $(BUILD)/test_patrons)" \
		waitforexitandrun "$(abspath $(WIN32_WINDOW_EXE))" --frames 30

run-wine-window: all $(WIN32_WINDOW_EXE)
	@test -d "$(VK_PATRON)" || { echo "[FAIL] vk.patron not found at $(VK_PATRON)"; exit 1; }
	@test -d "$(DXVK_PATRON)" || { echo "[FAIL] dxvk.patron not found at $(DXVK_PATRON) (provides dxgi.dll)"; exit 1; }
	@test -x "$(BLACKSMITH_RUNTIME)/bin/bs_shopkeep_runner" || { echo "[FAIL] bs_shopkeep_runner not found"; exit 1; }
	@rm -rf $(BUILD)/test_patrons && mkdir -p $(BUILD)/test_patrons $(BUILD)/wine_compat
	@cp -R $(BUNDLE) "$(VK_PATRON)" "$(DXVK_PATRON)" $(BUILD)/test_patrons/
	@if [ -d "$(GDI_PATRON)" ]; then cp -R "$(GDI_PATRON)" $(BUILD)/test_patrons/; fi
	@if [ -d "$(DISPLAY_PATRON)" ]; then cp -R "$(DISPLAY_PATRON)" $(BUILD)/test_patrons/; fi
	STEAM_COMPAT_DATA_PATH="$(abspath $(BUILD)/wine_compat)" \
	BLACKSMITH_WINE_APP="$(BLACKSMITH_WINE_APP)" \
	BLACKSMITH_PATRONS_DIR="$(abspath $(BUILD)/test_patrons)" \
	BS_CORE_STRICT=1 MTL_DEBUG_LAYER=1 VKD3D_DEBUG=warn VKD3D_SHADER_CACHE_PATH=0 \
	"$(BLACKSMITH_RUNTIME)/bin/bs_shopkeep_runner" \
		--no-app-bundle --direct-wine --no-ui-prompt --ignore-missing-patrons \
		--build-dir "$(BLACKSMITH_RUNTIME)/bin" \
		--drv-dir "$(BLACKSMITH_RUNTIME)/bin/drv" \
		--shelves-dir "$(BLACKSMITH_RUNTIME)/Shelves" \
		--patrons-dir "$(abspath $(BUILD)/test_patrons)" \
		waitforexitandrun "$(abspath $(WIN32_WINDOW_EXE))" $(WINDOW_ARGS)

$(BUILD)/test_p_vkd3d_window: tests/test_p_vkd3d_window.c tests/test_d3d12_scene3d_fixture.h include/p_vkd3d_contract.h $(S3D_VS_DXIL) $(S3D_PS_DXIL) $(NATIVE_DYLIB) $(BS_SDK_HOST_LIB_MK) | $(BUILD)
	$(BS_CC) $(BS_HOST_CFLAGS) -Iinclude -Itests -I$(GEN) \
		-I$(VKD3D_UPSTREAM_SRC)/include \
		-I$(VKD3D_MESON_DIR)/libs/vkd3d-common/libvkd3d_common.a.p \
		tests/test_p_vkd3d_window.c $(BS_HOST_LDFLAGS) -lm -o $@

test-window: all $(BUILD)/test_p_vkd3d_window
	@test -d "$(VK_PATRON)" || { echo "[SKIP] vk.patron not found at $(VK_PATRON)"; exit 0; }
	BS_CORE_STRICT=1 MTL_DEBUG_LAYER=1 VKD3D_DEBUG=warn VKD3D_SHADER_CACHE_PATH=0 $(BUILD)/test_p_vkd3d_window $(BUNDLE) "$(VK_PATRON)" --frames 30

run-window: all $(BUILD)/test_p_vkd3d_window
	@test -d "$(VK_PATRON)" || { echo "[FAIL] vk.patron not found at $(VK_PATRON)"; exit 1; }
	BS_CORE_STRICT=1 MTL_DEBUG_LAYER=1 VKD3D_DEBUG=warn VKD3D_SHADER_CACHE_PATH=0 $(BUILD)/test_p_vkd3d_window $(BUNDLE) "$(VK_PATRON)" $(WINDOW_ARGS)

install: all
	@mkdir -p "$(DESTDIR)$(PATRONS_INSTALL_DIR)"
	@rm -rf "$(DESTDIR)$(PATRONS_INSTALL_DIR)/$(PATRON_NAME).patron"
	@cp -R "$(BUNDLE)" "$(DESTDIR)$(PATRONS_INSTALL_DIR)/"
	@echo "[OK] Installed $(PATRON_NAME).patron -> $(DESTDIR)$(PATRONS_INSTALL_DIR)/"

release: audit
	@mkdir -p "$(RELEASE_DIR)/Patrons" "$(BUILD)/release"
	@rm -rf "$(RELEASE_DIR)/Patrons/$(PATRON_NAME).patron" "$(BUILD)/release/$(PATRON_NAME).patron.zip" "$(BUILD)/release/blacksmith-source.json"
	@cp -R "$(BUNDLE)" "$(RELEASE_DIR)/Patrons/"
	@codesign --verify --deep --strict "$(RELEASE_DIR)/Patrons/$(PATRON_NAME).patron" || { echo "[FAIL] codesign verify failed on released $(PATRON_NAME).patron"; exit 1; }
	@/usr/bin/ditto -c -k --keepParent "$(BUNDLE)" "$(BUILD)/release/$(PATRON_NAME).patron.zip"
	@python3 "$(BS_SDK_SOURCE_AUDIT)" --stamp-release \
		--source blacksmith-source.json \
		--out "$(BUILD)/release/blacksmith-source.json" \
		--tag "v$(PATRON_VERSION)" \
		--version "$(PATRON_VERSION)" \
		--asset "patron=$(BUILD)/release/$(PATRON_NAME).patron.zip"
	@echo "[OK] Staged $(PATRON_NAME).patron release -> $(RELEASE_DIR)/Patrons/$(PATRON_NAME).patron & $(BUILD)/release/$(PATRON_NAME).patron.zip"

clean:
	rm -rf $(BUILD)

-include $(OBJS:.o=.d)
