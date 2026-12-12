# SPDX-License-Identifier: Apache-2.0
# Included by build/make after it defines the boot and recovery inputs.

ifneq (,$(filter true,$(BOARD_AVB_ENABLE) $(BOARD_USES_RECOVERY_AS_BOOT) \
    $(BOARD_INCLUDE_DTB_IN_BOOTIMG) $(BOARD_INCLUDE_RECOVERY_DTBO) \
    $(BOARD_INCLUDE_RECOVERY_ACPIO) $(TARGET_NEEDS_OOR)))
$(error The a7y18lte Samsung DTBH recipe requires the legacy A7 boot and recovery layout)
endif

a7_dtbtool := $(HOST_OUT_EXECUTABLES)/dtbhtoolExynos$(HOST_EXECUTABLE_SUFFIX)
a7_boot_packer := $(HOST_OUT_EXECUTABLES)/a7_samsung_boot_pack$(HOST_EXECUTABLE_SUFFIX)
a7_dtb_dir := $(TARGET_OUT_INTERMEDIATES)/KERNEL_OBJ/arch/arm64/boot/dts/exynos
a7_dtbs := $(addprefix $(a7_dtb_dir)/exynos7885-a7y18lte_eur_open_,00.dtb 01.dtb 03.dtb)

INSTALLED_DTIMAGE_TARGET := $(PRODUCT_OUT)/dt.img

# Lineage's kernel rule builds DTBs before installing the kernel.
$(a7_dtbs): | $(INSTALLED_KERNEL_TARGET)
	$(hide) test -s "$@" || { echo "Missing A7 board DTB $@" >&2; exit 1; }

$(INSTALLED_DTIMAGE_TARGET): $(INSTALLED_KERNEL_TARGET) $(a7_dtbs) $(a7_dtbtool)
	$(hide) set -e; stage=$$(mktemp -d "$(dir $@).a7-dtbh.XXXXXX"); \
	    trap 'rm -rf "$$stage"' EXIT; \
	    cp $(a7_dtbs) "$$stage/"; \
	    $(a7_dtbtool) -s $(BOARD_KERNEL_PAGESIZE) -o "$$stage/dt.img" "$$stage"; \
	    chmod 0644 "$$stage/dt.img"; \
	    mv -f "$$stage/dt.img" "$@"

.PHONY: dtimage
dtimage: $(INSTALLED_DTIMAGE_TARGET)

# $(1): image inputs, $(2): board mkbootimg arguments, $(3): partition size
define a7-build-samsung-image
$(hide) set -e; stage=$$(mktemp -d "$(dir $@).a7-boot.XXXXXX"); \
    trap 'rm -rf "$$stage"' EXIT; \
    $(MKBOOTIMG) $(1) $(INTERNAL_MKBOOTIMG_VERSION_ARGS) $(2) --header_version 0 \
        --output "$$stage/v0.img"; \
    $(a7_boot_packer) --require-all-revisions --partition-size $(3) "$$stage/v0.img" \
        "$(INSTALLED_DTIMAGE_TARGET)" "$$stage/image"; \
    chmod 0644 "$$stage/image"; \
    mv -f "$$stage/image" "$@"
endef

ifneq ($(strip $(INSTALLED_BOOTIMAGE_TARGET)),)
$(INSTALLED_BOOTIMAGE_TARGET): $(INSTALLED_KERNEL_TARGET) $(INTERNAL_BOOTIMAGE_FILES) \
    $(MKBOOTIMG) $(INSTALLED_DTIMAGE_TARGET) $(a7_boot_packer)
	$(call a7-build-samsung-image,--kernel $(INSTALLED_KERNEL_TARGET) $(INTERNAL_BOOTIMAGE_ARGS),$(BOARD_MKBOOTIMG_ARGS),$(BOARD_BOOTIMAGE_PARTITION_SIZE))

$(call declare-container-license-metadata,$(INSTALLED_BOOTIMAGE_TARGET),SPDX-license-identifier-GPL-2.0-only SPDX-license-identifier-Apache-2.0,restricted notice,$(BUILD_SYSTEM)/LINUX_KERNEL_COPYING build/soong/licenses/LICENSE,"Boot Image",boot)
$(call declare-container-license-deps,$(INSTALLED_BOOTIMAGE_TARGET),$(INTERNAL_BOOTIMAGE_FILES),$(PRODUCT_OUT)/:/)
UNMOUNTED_NOTICE_VENDOR_DEPS += $(INSTALLED_BOOTIMAGE_TARGET)
endif

ifneq ($(strip $(INSTALLED_RECOVERYIMAGE_TARGET)),)
$(INSTALLED_RECOVERYIMAGE_TARGET): $(recoveryimage-deps) $(INSTALLED_DTIMAGE_TARGET) $(a7_boot_packer)
	$(call a7-build-samsung-image,$(INTERNAL_RECOVERYIMAGE_ARGS),$(BOARD_RECOVERY_MKBOOTIMG_ARGS),$(BOARD_RECOVERYIMAGE_PARTITION_SIZE))
endif
