# The watch / persist delivery: wait for GTA, stay resident and re-inject on every relaunch, and
# inject only once the player world is ready (the target manifest's player-ped anchor). The
# standalone package, OnionHEN and etaHEN builds pass these on the command line of a sub-make, so
# they apply to both ELFs and their build stamps. tools/build_universal.py builds the universal
# workers with the same settings; tests/policy/test_watch_settings.py keeps the two lists in agreement.
WATCH_SETTINGS := WORKER_REQUIRE_CONTEXT=1 PAYLOAD_LOADER_WAIT_FOR_GAME=1 \
	PAYLOAD_LOADER_PERSISTENT=1 PAYLOAD_LOADER_SP_READY=1 \
	PAYLOAD_LOADER_SP_READY_DEREF=1 PAYLOAD_LOADER_SP_READY_MODE=1 \
	PAYLOAD_LOADER_SP_READY_ADDR=$(GTAV_TARGET_PLAYER_PED_ANCHOR) \
	PAYLOAD_LOADER_SP_READY_DEREF_OFFSET=$(GTAV_TARGET_PLAYER_PED_OFFSET) \
	PAYLOAD_LOADER_SP_READY_CONFIRMATIONS=3
