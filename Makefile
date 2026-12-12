BUILD_DIR ?= build

.PHONY: build run
build:
	cmake -S . -B "$(BUILD_DIR)"
	cmake --build "$(BUILD_DIR)"

run: build
	"./$(BUILD_DIR)/DaraApi"
