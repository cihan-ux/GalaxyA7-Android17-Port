# SPDX-License-Identifier: Apache-2.0
# Experimental fragment for a verified Android 17 Treble VANILLA product.
# Inherit after the chosen Treble product; it does not select Binder/layout.
# The matching base.mk security patch must also be staged before building.

# Stock SM-A750F firmware reports VNDK 29. The generic bvN image inspected
# in this project carries 31..34 only. Its pinned manifest has v29 sources.
PRODUCT_EXTRA_VNDK_VERSIONS += 29

# Retain inherited camera/audio/RIL/GPU/media/biometrics services and policy.
# No GApps/microG inheritance, low-RAM flags or unmeasured heap/LMK changes.
