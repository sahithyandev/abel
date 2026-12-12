.PHONY: cli.configure cli.build cli.test cli.run cli.clean cli.coverage

cli.configure:
	$(CMAKE) -S . -B $(BUILD_DIR)

cli.build: cli.configure
	$(CMAKE) --build $(BUILD_DIR) --target abel

cli.test: cli.configure
	$(CMAKE) --build $(BUILD_DIR)
	ctest --test-dir $(BUILD_DIR) --output-on-failure

cli.run: cli.build
	$(BUILD_DIR)/apps/cli/abel $(ARGS)

cli.clean:
	$(CMAKE) --build $(BUILD_DIR) --target clean

cli.coverage:
	@mkdir -p coverage/native
	$(CMAKE) -S . -B coverage/build -DBUILD_TESTING=ON -DABEL_ENABLE_COVERAGE=ON
	$(CMAKE) --build coverage/build
	ctest --test-dir coverage/build --output-on-failure
	@cd coverage/native && \
	  gcov -p -o ../build/apps/cli/CMakeFiles/abel_tokenizer.dir/src/tokenizer.cpp.gcda ../../apps/cli/src/tokenizer.cpp > tokenizer.txt && \
	  gcov -p -o ../build/apps/cli/CMakeFiles/abel_parser.dir/src/parser.cpp.gcda ../../apps/cli/src/parser.cpp > parser.txt && \
	  gcov -p -o ../build/apps/cli/CMakeFiles/abel_evaluator.dir/src/evaluator.cpp.gcda ../../apps/cli/src/evaluator.cpp > evaluator.txt && \
	  gcov -p -o ../build/apps/cli/CMakeFiles/abel_cli.dir/src/cli.cpp.gcda ../../apps/cli/src/cli.cpp > cli.txt
