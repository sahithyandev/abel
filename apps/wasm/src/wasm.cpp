#include "evaluator.h"
#include "parser.h"
#include "tokenizer.h"

#include <emscripten/bind.h>

#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace abel::wasm {

int module_api_version() { return 1; }

struct ErrorResult {
    std::string category;
    std::string message;
    int line = 0;
    int column = 0;
};

struct RunResult {
    bool ok = false;
    std::string output;
    std::string value;
    ErrorResult error;
};

struct NotebookCellResult {
    bool ok = false;
    std::string output;
    std::string value;
    ErrorResult error;
};

RunResult run(const std::string &source) {
    std::ostringstream output;
    RunResult result;

    try {
        Evaluator evaluator(output);
        result.value = evaluator.evaluate(source).to_string();
        result.ok = true;
    } catch (const LexError &error) {
        result.error = {"lexical", error.what(), static_cast<int>(error.line()),
                        static_cast<int>(error.column())};
    } catch (const ParseError &error) {
        result.error = {"syntax", error.what(), static_cast<int>(error.line()),
                        static_cast<int>(error.column())};
    } catch (const RuntimeError &error) {
        result.error = {"runtime", error.what(), static_cast<int>(error.line()),
                        static_cast<int>(error.column())};
    }

    result.output = output.str();
    return result;
}

std::vector<NotebookCellResult>
run_notebook(const std::vector<std::string> &sources) {
    std::ostringstream output;
    Evaluator evaluator(output);
    std::vector<NotebookCellResult> results;

    for (const auto &source : sources) {
        NotebookCellResult result;
        const auto output_start = output.str().size();
        try {
            auto value = evaluator.evaluate_repl(parse(source));
            result.value = value ? value->to_string() : "null";
            result.ok = true;
        } catch (const LexError &error) {
            result.error = {"lexical", error.what(),
                            static_cast<int>(error.line()),
                            static_cast<int>(error.column())};
        } catch (const ParseError &error) {
            result.error = {"syntax", error.what(),
                            static_cast<int>(error.line()),
                            static_cast<int>(error.column())};
        } catch (const RuntimeError &error) {
            result.error = {"runtime", error.what(),
                            static_cast<int>(error.line()),
                            static_cast<int>(error.column())};
        }
        const auto all_output = output.str();
        result.output = all_output.substr(output_start);
        results.push_back(std::move(result));
        if (!results.back().ok)
            break;
    }

    return results;
}

std::vector<NotebookCellResult>
run_notebook_with_modules(const std::vector<std::string> &sources,
                          const std::map<std::string, std::string> &modules,
                          const std::string &source_path) {
    std::ostringstream output;
    Evaluator evaluator(output);
    evaluator.set_source_path(source_path);
    evaluator.set_module_loader(
        [modules](const std::string &path, const std::string &) {
            auto found = modules.find(path);
            if (found == modules.end())
                throw RuntimeError(RuntimeErrorCategory::InvalidArgument,
                                   "cannot open module '" + path + "'", 1, 1);
            return found->second;
        });
    std::vector<NotebookCellResult> results;
    for (const auto &source : sources) {
        NotebookCellResult result;
        const auto output_start = output.str().size();
        try {
            auto value = evaluator.evaluate_repl(parse(source));
            result.value = value ? value->to_string() : "null";
            result.ok = true;
        } catch (const LexError &error) {
            result.error = {"lexical", error.what(), (int)error.line(),
                            (int)error.column()};
        } catch (const ParseError &error) {
            result.error = {"syntax", error.what(), (int)error.line(),
                            (int)error.column()};
        } catch (const RuntimeError &error) {
            result.error = {"runtime", error.what(), (int)error.line(),
                            (int)error.column()};
        }
        const auto all_output = output.str();
        result.output = all_output.substr(output_start);
        results.push_back(std::move(result));
        if (!results.back().ok)
            break;
    }
    return results;
}

std::vector<NotebookCellResult> run_notebook_js(emscripten::val request) {
    const auto sources_value = request["sources"];
    const auto paths_value = request["modulePaths"];
    const auto contents_value = request["moduleSources"];
    const auto source_path_value = request["sourcePath"];
    if (!sources_value.isArray() || !paths_value.isArray() ||
        !contents_value.isArray())
        throw std::runtime_error("notebook runtime request arrays are invalid");
    if (!source_path_value.isString())
        throw std::runtime_error(
            "notebook runtime sourcePath must be a string");
    const auto paths = emscripten::vecFromJSArray<std::string>(paths_value);
    const auto contents =
        emscripten::vecFromJSArray<std::string>(contents_value);
    if (paths.size() != contents.size())
        throw std::runtime_error(
            "module path/source arrays have different lengths");
    std::map<std::string, std::string> module_map;
    for (std::size_t i = 0; i < paths.size(); ++i)
        module_map.emplace(paths[i], contents[i]);
    return run_notebook_with_modules(
        emscripten::vecFromJSArray<std::string>(sources_value), module_map,
        source_path_value.as<std::string>());
}

} // namespace abel::wasm

EMSCRIPTEN_BINDINGS(abel_wasm) {
    emscripten::value_object<abel::wasm::ErrorResult>("ErrorResult")
        .field("category", &abel::wasm::ErrorResult::category)
        .field("message", &abel::wasm::ErrorResult::message)
        .field("line", &abel::wasm::ErrorResult::line)
        .field("column", &abel::wasm::ErrorResult::column);
    emscripten::value_object<abel::wasm::RunResult>("RunResult")
        .field("ok", &abel::wasm::RunResult::ok)
        .field("output", &abel::wasm::RunResult::output)
        .field("value", &abel::wasm::RunResult::value)
        .field("error", &abel::wasm::RunResult::error);
    emscripten::value_object<abel::wasm::NotebookCellResult>(
        "NotebookCellResult")
        .field("ok", &abel::wasm::NotebookCellResult::ok)
        .field("output", &abel::wasm::NotebookCellResult::output)
        .field("value", &abel::wasm::NotebookCellResult::value)
        .field("error", &abel::wasm::NotebookCellResult::error);
    emscripten::register_vector<abel::wasm::NotebookCellResult>(
        "NotebookCellResultVector");
    emscripten::function("run", &abel::wasm::run);
    emscripten::function("moduleApiVersion", &abel::wasm::module_api_version);
    emscripten::function("runNotebook", &abel::wasm::run_notebook_js);
}
