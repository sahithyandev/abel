BUILD_DIR ?= build
CMAKE ?= cmake
BUN ?= bun
CLANG_FORMAT ?= clang-format
RUSTFMT ?= rustfmt

.DEFAULT_GOAL := help

# Each app and package owns its targets. Keep paths relative to the repository
# root so callers can use the same commands from any working directory.
include $(wildcard apps/*/Makefile packages/*/Makefile)

.PHONY: help test coverage fmt setup-hooks

help:
	@printf '%s\n' \
		'Abel development commands:' \
		'' \
		'CLI:' \
		'  make cli.configure   Configure the native CLI build' \
		'  make cli.build       Compile the native CLI' \
		'  make cli.test        Compile and run the C++ test suite' \
		'  make cli.run ARGS="file.abel"' \
		'  make cli.coverage    Generate native gcov coverage' \
		'  make cli.clean       Remove native build outputs' \
		'' \
		'Desktop:' \
		'  make desktop.dev            Start the Tauri desktop app' \
		'  make desktop.test           Run desktop JavaScript tests' \
		'  make desktop.tauri-test     Run desktop Rust tests' \
		'  make desktop.coverage       Generate desktop LCOV coverage' \
		'  make desktop.tauri-coverage Generate desktop Rust coverage' \
		'' \
		'Docs:' \
		'  make docs.build     Build the documentation site' \
		'  make docs.dev       Start the documentation site locally' \
		'  make docs.test      Run documentation tests' \
		'  make docs.coverage  Generate documentation LCOV coverage' \
		'' \
		'WASM:' \
		'  make wasm.build     Build the WebAssembly runtime' \
		'  make wasm.test      Run WebAssembly tests' \
		'  make wasm.coverage  Generate WebAssembly LCOV coverage' \
		'' \
		'Repository:' \
		'  make test     Run all app tests' \
		'  make coverage     Generate all coverage reports' \
		'  make fmt          Format all tracked source files' \
		'  make setup-hooks  Enable the repository Git hooks'

setup-hooks:
	./scripts/setup-git-hooks.sh

fmt:
	@if ! command -v "$(CLANG_FORMAT)" >/dev/null 2>&1; then \
		echo "clang-format is required to format C/C++ files" >&2; \
		exit 1; \
	fi
	@if ! command -v "$(RUSTFMT)" >/dev/null 2>&1; then \
		echo "rustfmt is required to format Rust files" >&2; \
		exit 1; \
	fi
	$(BUN) fmt .
	@git ls-files -- '*.c' '*.cc' '*.cpp' '*.cxx' '*.h' '*.hh' '*.hpp' '*.hxx' | \
	while IFS= read -r file; do \
		[ -n "$$file" ] || continue; \
		"$(CLANG_FORMAT)" -i --style=file -- "$$file"; \
	done
	@git ls-files -- '*.rs' | \
	while IFS= read -r file; do \
		[ -n "$$file" ] || continue; \
		"$(RUSTFMT)" "$$file"; \
	done

test: cli.test desktop.test wasm.test docs.test desktop.tauri-test

coverage: cli.coverage desktop.coverage wasm.coverage docs.coverage desktop.tauri-coverage
