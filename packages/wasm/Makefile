.PHONY: wasm.build wasm.test wasm.coverage

wasm.build:
	$(BUN) run --cwd packages/wasm build

wasm.test:
	$(BUN) run --cwd packages/wasm test

wasm.coverage:
	@mkdir -p coverage/wasm
	$(BUN) run --cwd packages/wasm test --coverage --coverage-reporter=lcov --coverage-dir ../../coverage/wasm
