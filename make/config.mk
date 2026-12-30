PS5_PAYLOAD_SDK ?= $(HOME)/Projects/PS5/ps5-payload-sdk
PS5_LLVM_MAJOR ?= 20
# Diagnostic escape hatch only. Publication builds use the pinned major above; setting this to 1
# records the exception in build-config.json and must be followed by a fresh hardware gate.
GTAV_ALLOW_UNVALIDATED_TOOLCHAIN ?= 0

# Does the installed SDK provide kernel_proc_copyin/copyout? Those try the debug-memory path and
# then fall back to a page-table walk + kernel direct-map write. That fallback is mandatory on
# firmware >= 8.40, where the debug-memory WRITE service is refused outright (EPERM; see
# src/payload_loader/main.c). Older SDKs only ship mdbg_copyin/copyout, so this is detected
# rather than assumed: the loader keeps building against either, and CI's SDK release decides
# which path it gets.
GTAV_SDK_HAS_PROC_COPYIO := $(shell grep -qs 'kernel_proc_copyin' \
  "$(PS5_PAYLOAD_SDK)/target/include/ps5/kernel.h" && echo 1 || echo 0)
# The console's address: set PS5_HOST=<console-ip> for the deploy targets (no default).
PS5_HOST ?=
PS5_PORT ?= 9021
# The console's FTP server; etaHEN's built-in FTP listens on 1337 instead (PS5_FTP_PORT=1337).
PS5_FTP_PORT ?= 2121
PS5DEBUG_PORT ?= 744
PYTHON ?= python3
GTAV_BUILD_PROFILE ?= production
GTAV_DELIVERY ?= standalone
# Standalone payloads are self-contained by default. Keep the staged-worker lane available as an
# explicit development override, but never make end users supply the worker beside the daemon.
GTAV_MENU_EMBEDDED_WORKER ?= 1
ONIONHEN_PLUGIN_VERSION ?= 1.03
ONIONHEN_PACKAGE_DIR ?= build/pkg/$(GTAV_TARGET)/onionhen
ETAHEN_PLUGIN_VERSION ?= 1.00
ETAHEN_RUNTIME_VERSION ?= $(ETAHEN_PLUGIN_VERSION)
ETAHEN_PACKAGE_DIR ?= build/pkg/$(GTAV_TARGET)/etahen
ETAHEN_RUNTIME ?= 0

# The primary target remains 01.010.002. Other exact targets are admitted only by a schema-2 JSON
# profile whose input hashes, toolchain, features, and injection lane validate before make expands.
GTAV_TARGET ?= ppsa04264-01.010.002
GTAV_TARGET_MANIFEST := data/targets/$(GTAV_TARGET).json
# The target's build settings (GTAV_TARGET_*: the profile, the loader readiness and cave values, the
# loader and worker target flags, the manifest hash) come from one generated fragment, so a parse
# runs no target tool. tools/target_build_config.py validates the manifest and its hashed inputs and
# writes the fragment; the rule below rewrites it when the manifest, an input or a generator changes,
# and make then reads its makefiles again. A missing fragment, or one another version of the
# generator wrote, is written during this parse, so the profiles already see its values. Every
# include is a plain one: a failed rewrite stops make instead of leaving the old values in place.
GTAV_TARGET_CONFIG_MK := build/targets/$(GTAV_TARGET)/config.mk
ifneq ($(wildcard $(GTAV_TARGET_CONFIG_MK)),)
include $(GTAV_TARGET_CONFIG_MK)
endif
ifneq ($(GTAV_TARGET_CONFIG_FORMAT),2)
ifneq ($(shell $(PYTHON) tools/target_build_config.py --target-manifest $(GTAV_TARGET_MANIFEST) \
	--make-fragment $(GTAV_TARGET_CONFIG_MK) && echo ok),ok)
$(error invalid or missing target profile: $(GTAV_TARGET_MANIFEST))
endif
include $(GTAV_TARGET_CONFIG_MK)
endif
$(GTAV_TARGET_CONFIG_MK): $(GTAV_TARGET_MANIFEST) tools/target_build_config.py tools/target_loader_config.py \
		tools/feature_menu_target_cflags.py tools/gtavmenu_tools/target_profile.py
	$(PYTHON) tools/target_build_config.py --target-manifest $(GTAV_TARGET_MANIFEST) --make-fragment $@

# Defaults below remain conservative for direct variable inspection. make/profiles/production.mk
# turns on the complete validated feature set; make/profiles/smoke.mk selects the inert link check.
FEATURE_MENU_ENABLE_NATIVE_FEATURES ?= 1
FEATURE_MENU_ENABLE_FRAME_HOOK ?= 0
FRAME_HOOK_EXTERNAL_INSTALL ?= 0
FRAME_HOOK_CAPTURE_CONTEXT ?= 0
GTAV_MENU_ENABLE_WORKER_TEXT_OVERLAY ?= 1
GTAV_MENU_ENABLE_TOASTS ?= 1
GTAV_MENU_ENABLE_VEHICLE_PREVIEW ?= 0
GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM ?= 0
RENDER_PHASE_INTERCEPT ?= 0
GTAV_MENU_PHASE_DRAW_LIST ?= 0

# The generated header and target manifest are the only publication-side target inputs.
GTAV_MENU_NATIVE_ADDRESSES_HEADER ?= "$(GTAV_TARGET_NATIVE_HEADER)"
GTAV_MENU_SCRIPT_GLOBALS_HEADER ?= "$(GTAV_TARGET_SCRIPT_HEADER)"
PAYLOAD_LOADER_CAVE_ADDR ?= $(GTAV_TARGET_CAVE_ADDR)
PAYLOAD_LOADER_CAVE_ALLOC ?= $(GTAV_TARGET_CAVE_ALLOC)

FEATURE_MENU_TARGET_ID ?= GTAV_FEATURE_MENU

# Worker and delivery settings with validated production meaning. The profiles own the feature
# gates; watch/OnionHEN override only context readiness and persistence.
FEATURE_MENU_INTERVAL ?= 1
FEATURE_MENU_MAX_TICKS ?= 0
FEATURE_MENU_GATE_MAINTHREAD ?= 1
SCRIPT_GLOBALS ?= 0
WORKER_REQUIRE_CONTEXT ?= 0
