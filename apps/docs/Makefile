.PHONY: docs.build docs.dev docs.test docs.coverage

docs.build:
	$(BUN) run --cwd apps/docs build

docs.dev:
	$(BUN) run --cwd apps/docs dev

docs.test:
	$(BUN) run --cwd apps/docs test

docs.coverage:
	@mkdir -p coverage/docs
	$(BUN) run --cwd apps/docs test --coverage --coverage-reporter=lcov --coverage-dir ../../coverage/docs
