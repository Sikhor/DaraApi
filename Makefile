BUILD_DIR ?= build

.PHONY: build run StartServer StartServerBackground CheckServer CheckMobGrants
build:
	cmake -S . -B "$(BUILD_DIR)"
	cmake --build "$(BUILD_DIR)"

run StartServer StartServerBackground CheckServer CheckMobGrants: private SHELL := /bin/bash

# DaraApi inherits fd 9, so the lock lasts until the foreground or nohup process exits.
run StartServer StartServerBackground:
	@set -e; exec 9>>.DaraApi.lock; \
	flock -n 9 || { echo "DaraApi is already starting or running. Stop it first." >&2; exit 1; }; \
	$(MAKE_COMMAND) --no-print-directory build; \
	if [[ "$@" != run ]]; then set -a; source ./.env; fi; \
	if [[ "$@" != StartServerBackground ]]; then exec "./$(BUILD_DIR)/DaraApi"; fi; \
	umask 077; mkdir -p log; \
	nohup "./$(BUILD_DIR)/DaraApi" </dev/null >>log/DaraApi.log 2>&1 & \
	pid=$$!; sleep 0.3; \
	if ! kill -0 "$$pid" 2>/dev/null; then \
		echo "DaraApi exited during startup. Check log/DaraApi.log" >&2; exit 1; \
	fi; \
	echo "DaraApi started (PID $$pid). Log: log/DaraApi.log"

CheckMobGrants: build
	@set -ea; source ./.env; exec "./$(BUILD_DIR)/DaraApi" CheckMobGrants

CheckServer:
	@set -ea; source ./.env; \
	exec curl --disable --noproxy '*' --fail --silent --show-error --max-time 5 \
		--write-out '\n' "http://127.0.0.1:$${DARA_API_PORT:-8080}/health"
