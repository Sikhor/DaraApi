BUILD_DIR ?= build

.PHONY: build run StartServer CheckServer CheckMobGrants
build:
	cmake -S . -B "$(BUILD_DIR)"
	cmake --build "$(BUILD_DIR)"

run: build
	"./$(BUILD_DIR)/DaraApi"

StartServer CheckServer CheckMobGrants: private SHELL := /bin/bash

StartServer: build
	@set -ea; source ./.env; exec "./$(BUILD_DIR)/DaraApi"

CheckMobGrants: build
	@set -ea; source ./.env; exec "./$(BUILD_DIR)/DaraApi" CheckMobGrants

CheckServer:
	@set -ea; source ./.env; \
	exec curl --disable --noproxy '*' --fail --silent --show-error --max-time 5 \
		--write-out '\n' "http://127.0.0.1:$${DARA_API_PORT:-8080}/health"
