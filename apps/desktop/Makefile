.PHONY: desktop.dev desktop.test desktop.tauri-test desktop.coverage desktop.tauri-coverage

desktop.dev:
	$(BUN) run --cwd apps/desktop tauri dev

desktop.test:
	$(BUN) run --cwd apps/desktop test

desktop.tauri-test:
	cargo test --manifest-path apps/desktop/src-tauri/Cargo.toml

desktop.coverage:
	@mkdir -p coverage/desktop
	$(BUN) run --cwd apps/desktop test --coverage --coverage-reporter=lcov --coverage-dir ../../coverage/desktop

desktop.tauri-coverage:
	@if cargo llvm-cov --version >/dev/null 2>&1; then \
		cargo llvm-cov --manifest-path apps/desktop/src-tauri/Cargo.toml --lcov --output-path coverage/tauri.lcov; \
	else \
		echo 'Rust coverage skipped: install cargo-llvm-cov to generate coverage/tauri.lcov'; \
	fi
