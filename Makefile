# Standalone Blacksmith Patron: vkd3d.patron
# Builds strictly against an installed Blacksmith SDK (zero Blacksmith repo access).

BLACKSMITH_SDK      ?= /Applications/Blacksmith/SDK
PATRONS_INSTALL_DIR ?= /Applications/Blacksmith/Patrons
DESTDIR             ?=

include $(BLACKSMITH_SDK)/share/blacksmith-sdk.mk

PATRON_NAME     := vkd3d
PATRON_TITLE    := VKD3D-Proton (D3D12 over Vulkan)
PATRON_VERSION  := 3.2.0
PATRON_PROVIDES := driver.d3d12
PATRON_REQUIRES := driver.vk
VK_PATRON ?= ../vk.patron/build/vk.patron
VULKAN_SDK_ROOT ?= $(firstword $(wildcard $(HOME)/VulkanSDK/*/macOS /usr/local))
VK_ICD_INC := -I$(VULKAN_SDK_ROOT)/include

BUILD      := build
OBJ        := $(BUILD)/obj
BUNDLE     := $(BUILD)/$(PATRON_NAME).patron
BUNDLE_BIN := $(BUNDLE)/Contents/MacOS/$(PATRON_NAME)

C_SRCS     := src/p_vkd3d_session.c src/p_vkd3d_loader.c src/p_vkd3d_core.c
OBJS       := $(patsubst src/%.c,$(OBJ)/%.o,$(C_SRCS))
ENTRY_OBJ  := $(OBJ)/p_entry_$(PATRON_NAME).o
LOCAL_INC  := -Iinclude -Isrc

.PHONY: all audit test install clean

all: $(BUNDLE_BIN)

$(OBJ) $(BUILD):
	@mkdir -p $@

$(OBJ)/%.o: src/%.c | $(OBJ)
	$(BS_CC) $(BS_PATRON_CFLAGS) $(LOCAL_INC) -MMD -MP -c $< -o $@

$(ENTRY_OBJ): $(BS_SDK_ENTRY_C) | $(OBJ)
	$(BS_CC) $(BS_PATRON_CFLAGS) -DBS_PATRON_ENTRY_FN=p_$(PATRON_NAME)_get_contract_v1 \
		-DBS_PATRON_META_STEM='"$(PATRON_NAME)"' -DBS_PATRON_META_TITLE='"$(PATRON_TITLE)"' \
		-c $< -o $@

$(BUNDLE_BIN): $(OBJS) $(ENTRY_OBJ) $(BS_SDK_HOST_LIB) | $(BUILD)
	$(BS_CC) $(BS_PATRON_LDFLAGS) -o $(OBJ)/$(PATRON_NAME).bin $(OBJS) $(ENTRY_OBJ) $(BS_SDK_HOST_LIB)
	$(BS_SDK_PACK) --name "$(PATRON_NAME)" --bin "$(OBJ)/$(PATRON_NAME).bin" --out "$(BUNDLE)" \
		--title "$(PATRON_TITLE)" --version "$(PATRON_VERSION)" \
		--provides "$(PATRON_PROVIDES)" --requires "$(PATRON_REQUIRES)"
	@rm -f "$(OBJ)/$(PATRON_NAME).bin"

audit: all
	@test -f $(BUNDLE_BIN) || { echo "[FAIL] missing $(BUNDLE_BIN)"; exit 1; }
	@test -f $(BUNDLE)/Contents/Info.plist || { echo "[FAIL] missing Info.plist"; exit 1; }
	@test -f $(BUNDLE)/Contents/Resources/manifest.conf || { echo "[FAIL] missing manifest.conf"; exit 1; }
	@otool -hv $(BUNDLE_BIN) | grep -q 'BUNDLE' || { echo "[FAIL] $(BUNDLE_BIN) is not MH_BUNDLE"; exit 1; }
	@exp=$$(nm -gU $(BUNDLE_BIN) | awk '{print $$3}' | sort); \
	  [ "$$exp" = "_bs_forge_plugin_get_abi_v1" ] || { echo "[FAIL] bad exports: $$exp"; exit 1; }
	@bad_fw=$$(otool -L $(BUNDLE_BIN) | tail -n +2 | grep -E '/System/Library/Frameworks/' || true); \
	  [ -z "$$bad_fw" ] || { echo "[FAIL] forbidden Apple framework: $$bad_fw"; exit 1; }
	@bad_dep=$$(otool -L $(BUNDLE_BIN) | tail -n +2 | grep -vE '^[[:space:]]*(/usr/lib/|@rpath/|@loader_path/)' || true); \
	  [ -z "$$bad_dep" ] || { echo "[FAIL] unexpected dylib dep: $$bad_dep"; exit 1; }
	@if nm -u $(BUNDLE_BIN) | grep -E '_bs_(core|host|ingress|window|surface_window|anvil|tongs|cast|smelter)_|_core_(sync|resource|shader|cmd|polish|display)_'; then \
	  echo "[FAIL] forbidden direct Blacksmith internal symbol import!"; exit 1; \
	fi
	@if nm -m $(OBJS) $(ENTRY_OBJ) | grep -E '__DATA,__(data|bss|common)' | grep -v '__DATA,__const' | grep -v 'non-external ltmp'; then \
	  echo "[FAIL] Rule-6 mutable global detected!"; exit 1; \
	fi
	@codesign --verify --deep --strict $(BUNDLE) || { echo "[FAIL] codesign verify failed"; exit 1; }
	@echo "[PASS] $(PATRON_NAME).patron standalone SDK audit clean (MH_BUNDLE, 1 export, 0 frameworks, 0 globals, codesign OK)"

test: all
	$(BS_CC) $(BS_HOST_CFLAGS) -Iinclude $(VK_ICD_INC) tests/test_p_vkd3d_gpu.c $(BS_HOST_LDFLAGS) -o $(BUILD)/test_p_vkd3d_gpu
	@test -d "$(VK_PATRON)" || { echo "[SKIP] vk.patron not found at $(VK_PATRON)"; exit 0; }
	@mkdir -p $(BUILD)/test_patrons && rm -rf $(BUILD)/test_patrons/* && cp -R $(BUNDLE) "$(VK_PATRON)" $(BUILD)/test_patrons/
	BS_CORE_STRICT=1 MTL_DEBUG_LAYER=1 $(BUILD)/test_p_vkd3d_gpu $(BUNDLE) "$(VK_PATRON)" $(BUILD)/test_patrons

install: all
	@mkdir -p "$(DESTDIR)$(PATRONS_INSTALL_DIR)"
	@rm -rf "$(DESTDIR)$(PATRONS_INSTALL_DIR)/$(PATRON_NAME).patron"
	@cp -R "$(BUNDLE)" "$(DESTDIR)$(PATRONS_INSTALL_DIR)/"
	@echo "[OK] Installed $(PATRON_NAME).patron -> $(DESTDIR)$(PATRONS_INSTALL_DIR)/"

clean:
	rm -rf $(BUILD)

-include $(OBJS:.o=.d)
