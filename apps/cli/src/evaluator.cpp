#include "evaluator.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace abel {

struct Callable {
    virtual ~Callable() = default;
    virtual Value call(const std::vector<Value> &arguments,
                       SourceLocation location) = 0;
};

struct Environment {
    explicit Environment(std::shared_ptr<Environment> parent = nullptr)
        : parent(std::move(parent)) {}
    std::unordered_map<std::string, Value> values;
    std::shared_ptr<Environment> parent;
    std::shared_ptr<Instance> receiver;
};

struct ClassObject {
    std::string name;
    std::unordered_map<std::string, const FunctionStatement *> methods;
    std::shared_ptr<Environment> closure;
};

struct Instance {
    explicit Instance(std::shared_ptr<ClassObject> klass)
        : klass(std::move(klass)) {}
    std::shared_ptr<ClassObject> klass;
    std::unordered_map<std::string, Value> fields;
};

namespace {

std::string diagnostic(std::string message, std::size_t line,
                       std::size_t column) {
    std::ostringstream out;
    out << message << " at line " << line << ", column " << column;
    return out.str();
}

struct NativeCallable final : Callable {
    NativeCallable(
        std::size_t arity,
        std::function<Value(const std::vector<Value> &, SourceLocation)> fn)
        : arity(arity), fn(std::move(fn)) {}
    std::size_t arity;
    std::function<Value(const std::vector<Value> &, SourceLocation)> fn;
    Value call(const std::vector<Value> &arguments,
               SourceLocation location) override {
        if (arguments.size() != arity) {
            throw RuntimeError(RuntimeErrorCategory::ArityMismatch,
                               "wrong number of arguments", location.line,
                               location.column);
        }
        return fn(arguments, location);
    }
};

struct UserCallable final : Callable {
    std::vector<std::string> parameters;
    const BlockStatement *body;
    std::shared_ptr<Environment> closure;
    std::shared_ptr<Instance> receiver;
    std::function<Value(const BlockStatement &, std::shared_ptr<Environment>)>
        execute;
    Value call(const std::vector<Value> &arguments,
               SourceLocation location) override {
        if (arguments.size() != parameters.size()) {
            throw RuntimeError(RuntimeErrorCategory::ArityMismatch,
                               "wrong number of arguments", location.line,
                               location.column);
        }
        auto environment = std::make_shared<Environment>(closure);
        environment->receiver = receiver;
        for (std::size_t i = 0; i < parameters.size(); ++i)
            environment->values[parameters[i]] = arguments[i];
        return execute(*body, std::move(environment));
    }
};

bool equal_values(const Value &left, const Value &right);

class Runner {
  public:
    using ModuleCache =
        std::unordered_map<std::string, std::unordered_map<std::string, Value>>;
    Runner(std::ostream &output, std::shared_ptr<Environment> globals,
           Evaluator::ModuleLoader loader = {}, std::string source_path = {},
           std::shared_ptr<ModuleCache> cache = std::make_shared<ModuleCache>(),
           std::vector<std::shared_ptr<Program>> *programs = nullptr,
           std::vector<std::shared_ptr<Runner>> *retained_runners = nullptr)
        : globals_(std::move(globals)), environment_(globals_),
          loader_(std::move(loader)), source_path_(std::move(source_path)),
          module_cache_(std::move(cache)), programs_(programs),
          retained_runners_(retained_runners), output_(&output) {}

    Value run(const Program &program) {
        execute_statements(program.statements);
        return Value();
    }

    std::optional<Value> run_repl(const Program &program) {
        std::optional<Value> result;
        for (const auto &statement : program.statements) {
            if (auto *expression_statement =
                    dynamic_cast<const ExpressionStatement *>(
                        statement.get())) {
                result = expression_value(*expression_statement->expression);
            } else {
                execute(*statement);
            }
        }
        return result;
    }

    Value expression(const Expression &expression) {
        if (auto *literal =
                dynamic_cast<const LiteralExpression *>(&expression))
            return literal_value(*literal);
        if (auto *variable =
                dynamic_cast<const VariableExpression *>(&expression))
            return lookup(variable->name, expression.location);
        if (auto *array = dynamic_cast<const ArrayExpression *>(&expression)) {
            Array result;
            for (const auto &element : array->elements)
                result.push_back(expression_value(*element));
            return Value(std::move(result));
        }
        if (auto *unary = dynamic_cast<const UnaryExpression *>(&expression)) {
            Value value = expression_value(*unary->operand);
            if (unary->op == TokenKind::Not)
                return Value(!value.truthy());
            if (value.kind() != Value::Kind::Number)
                fail(RuntimeErrorCategory::TypeError,
                     "unary '-' requires a number", expression.location);
            return Value(-value.as_number());
        }
        if (auto *binary = dynamic_cast<const BinaryExpression *>(&expression))
            return binary_value(*binary);
        if (auto *call = dynamic_cast<const CallExpression *>(&expression)) {
            Value callee = expression_value(*call->callee);
            if (callee.kind() != Value::Kind::Function &&
                callee.kind() != Value::Kind::Class)
                fail(RuntimeErrorCategory::NotCallable, "value is not callable",
                     expression.location);
            std::vector<Value> arguments;
            for (const auto &argument : call->arguments)
                arguments.push_back(expression_value(*argument));
            if (callee.kind() == Value::Kind::Function)
                return callee.as_callable()->call(arguments,
                                                  expression.location);
            if (callee.kind() == Value::Kind::Class)
                return instantiate(callee.as_class(), arguments,
                                   expression.location);
            fail(RuntimeErrorCategory::NotCallable, "value is not callable",
                 expression.location);
        }
        if (auto *member =
                dynamic_cast<const MemberExpression *>(&expression)) {
            Value object = expression_value(*member->object);
            return get_member(object, member->name, expression.location);
        }
        auto *index = dynamic_cast<const IndexExpression *>(&expression);
        Value object = expression_value(*index->object);
        Value position = expression_value(*index->index);
        if (object.kind() == Value::Kind::Instance)
            return invoke_operator(object.as_instance(), "[]", {position},
                                   expression.location);
        return indexed(object, position, expression.location);
    }

    void execute(const Statement &statement) {
        if (auto *import = dynamic_cast<const ImportStatement *>(&statement)) {
            std::unordered_map<std::string, Value> exports;
            if (import->path == "math") {
                for (const auto *name : {"sum", "min", "max", "abs", "sqrt"})
                    exports.emplace(name, lookup(name, statement.location));
            } else {
                if (!loader_ || source_path_.empty())
                    fail(RuntimeErrorCategory::InvalidArgument,
                         "file imports require a source file",
                         statement.location);
                const std::string key =
                    (std::filesystem::path(source_path_).parent_path() /
                     import->path)
                        .lexically_normal()
                        .string();
                auto cached = module_cache_->find(key);
                if (cached != module_cache_->end())
                    exports = cached->second;
                else {
                    if (loading_.count(key))
                        fail(RuntimeErrorCategory::InvalidArgument,
                             "circular import", statement.location);
                    loading_.insert(key);
                    try {
                        auto program = std::make_shared<Program>(
                            parse(loader_(key, source_path_)));
                        if (programs_)
                            programs_->push_back(program);
                        auto module_env =
                            std::make_shared<Environment>(globals_);
                        auto module_runner = std::make_shared<Runner>(
                            *output_, globals_, loader_, key, module_cache_,
                            programs_, retained_runners_);
                        module_runner->environment_ = module_env;
                        if (retained_runners_)
                            retained_runners_->push_back(module_runner);
                        module_runner->execute_statements(program->statements);
                        for (const auto &item : program->statements) {
                            std::string name;
                            bool exported = false;
                            if (auto *fn =
                                    dynamic_cast<const FunctionStatement *>(
                                        item.get())) {
                                name = fn->name;
                                exported = fn->exported;
                            } else if (auto *klass =
                                           dynamic_cast<const ClassStatement *>(
                                               item.get())) {
                                name = klass->name;
                                exported = klass->exported;
                            } else if (auto *assignment = dynamic_cast<
                                           const AssignmentStatement *>(
                                           item.get())) {
                                if (auto *variable = dynamic_cast<
                                        const VariableExpression *>(
                                        assignment->target.get()))
                                    name = variable->name;
                                exported = assignment->exported;
                            }
                            if (exported && module_env->values.count(name))
                                exports[name] = module_env->values.at(name);
                        }
                        loading_.erase(key);
                        module_cache_->emplace(key, exports);
                    } catch (...) {
                        loading_.erase(key);
                        throw;
                    }
                }
            }
            for (const auto &name : import->names) {
                auto found = exports.find(name.first);
                if (found == exports.end())
                    fail(RuntimeErrorCategory::UndefinedName,
                         "module does not export '" + name.first + "'",
                         statement.location);
                environment_->values[name.second] = found->second;
            }
            return;
        }
        if (auto *block = dynamic_cast<const BlockStatement *>(&statement)) {
            execute_statements(block->statements);
            return;
        }
        if (auto *expr =
                dynamic_cast<const ExpressionStatement *>(&statement)) {
            expression_value(*expr->expression);
            return;
        }
        if (auto *assignment =
                dynamic_cast<const AssignmentStatement *>(&statement)) {
            Value value = expression_value(*assignment->value);
            if (auto *variable = dynamic_cast<const VariableExpression *>(
                    assignment->target.get()))
                assign(variable->name, value);
            else if (auto *member = dynamic_cast<const MemberExpression *>(
                         assignment->target.get())) {
                Value object = expression_value(*member->object);
                if (object.kind() != Value::Kind::Instance)
                    fail(RuntimeErrorCategory::TypeError,
                         "property assignment requires an instance",
                         statement.location);
                object.as_instance()->fields[member->name] = value;
            } else {
                auto *index = dynamic_cast<const IndexExpression *>(
                    assignment->target.get());
                Value object = expression_value(*index->object);
                Value position = expression_value(*index->index);
                if (object.kind() == Value::Kind::Instance) {
                    (void)invoke_operator(object.as_instance(),
                                          "[]=", {position, value},
                                          statement.location);
                    return;
                }
                set_index(object, position, value, statement.location);
            }
            return;
        }
        if (auto *conditional = dynamic_cast<const IfStatement *>(&statement)) {
            if (expression_value(*conditional->condition).truthy())
                execute(*conditional->then_branch);
            else if (conditional->else_branch)
                execute(*conditional->else_branch);
            return;
        }
        if (auto *loop = dynamic_cast<const WhileStatement *>(&statement)) {
            while (expression_value(*loop->condition).truthy())
                execute(*loop->body);
            return;
        }
        if (auto *loop = dynamic_cast<const ForStatement *>(&statement)) {
            Value iterable = expression_value(*loop->iterable);
            if (iterable.kind() != Value::Kind::Array)
                fail(RuntimeErrorCategory::TypeError, "for requires an array",
                     statement.location);
            for (const Value &item : iterable.as_array()) {
                assign(loop->variable, item, false);
                execute(*loop->body);
            }
            return;
        }
        if (auto *function =
                dynamic_cast<const FunctionStatement *>(&statement)) {
            assign(function->name,
                   Value(make_user_callable(*function, environment_)), false);
            return;
        }
        if (auto *klass = dynamic_cast<const ClassStatement *>(&statement)) {
            auto value = std::make_shared<ClassObject>();
            value->name = klass->name;
            value->closure = environment_;
            for (const auto &method : klass->methods)
                value->methods[method->name] = method.get();
            assign(klass->name, Value(std::move(value)), false);
            return;
        }
        if (auto *returned =
                dynamic_cast<const ReturnStatement *>(&statement)) {
            if (!in_function_)
                fail(RuntimeErrorCategory::ReturnOutsideFunction,
                     "return outside a function", statement.location);
            throw ReturnSignal(
                returned->value ? expression_value(*returned->value) : Value());
        }
    }

    Value lookup(const std::string &name, SourceLocation location) {
        for (auto current = environment_; current; current = current->parent) {
            auto found = current->values.find(name);
            if (found != current->values.end())
                return found->second;
            if (current->receiver) {
                auto field = current->receiver->fields.find(name);
                if (field != current->receiver->fields.end())
                    return field->second;
                auto method = current->receiver->klass->methods.find(name);
                if (method != current->receiver->klass->methods.end())
                    return Value(make_user_callable(
                        *method->second, current->receiver->klass->closure,
                        current->receiver));
            }
        }
        fail(RuntimeErrorCategory::UndefinedName,
             "undefined name '" + name + "'", location);
    }

  private:
    struct ReturnSignal {
        explicit ReturnSignal(Value value) : value(std::move(value)) {}
        Value value;
    };
    std::shared_ptr<Environment> globals_, environment_;
    Evaluator::ModuleLoader loader_;
    std::string source_path_;
    std::shared_ptr<ModuleCache> module_cache_;
    std::vector<std::shared_ptr<Program>> *programs_;
    std::vector<std::shared_ptr<Runner>> *retained_runners_;
    std::ostream *output_ = nullptr;
    static inline std::unordered_set<std::string> loading_;
    bool in_function_ = false;
    Value expression_value(const Expression &e) { return expression(e); }
    [[noreturn]] void fail(RuntimeErrorCategory category,
                           const std::string &message,
                           SourceLocation location) const {
        throw RuntimeError(category, message, location.line, location.column);
    }
    void execute_statements(const std::vector<StatementPtr> &statements) {
        for (const auto &statement : statements)
            execute(*statement);
    }
    void assign(const std::string &name, const Value &value,
                bool create_field_if_missing = true) {
        std::shared_ptr<Instance> receiver;
        for (auto current = environment_; current; current = current->parent) {
            if (current->values.count(name)) {
                current->values[name] = value;
                return;
            }
            if (!receiver && current->receiver)
                receiver = current->receiver;
            if (current->receiver && current->receiver->fields.count(name)) {
                current->receiver->fields[name] = value;
                return;
            }
        }
        if (receiver && create_field_if_missing) {
            receiver->fields[name] = value;
            return;
        }
        environment_->values[name] = value;
    }

    std::shared_ptr<UserCallable>
    make_user_callable(const FunctionStatement &function,
                       std::shared_ptr<Environment> closure,
                       std::shared_ptr<Instance> receiver = nullptr) {
        auto callable = std::make_shared<UserCallable>();
        callable->parameters = function.parameters;
        callable->body = function.body.get();
        callable->closure = std::move(closure);
        callable->receiver = std::move(receiver);
        callable->execute = [this](const BlockStatement &body,
                                   std::shared_ptr<Environment> env) {
            auto saved = environment_;
            auto saved_function = in_function_;
            environment_ = std::move(env);
            in_function_ = true;
            try {
                execute(body);
            } catch (const ReturnSignal &signal) {
                environment_ = std::move(saved);
                in_function_ = saved_function;
                return signal.value;
            } catch (...) {
                environment_ = std::move(saved);
                in_function_ = saved_function;
                throw;
            }
            environment_ = std::move(saved);
            in_function_ = saved_function;
            return Value();
        };
        return callable;
    }

    Value get_member(const Value &object, const std::string &name,
                     SourceLocation location) {
        if (object.kind() != Value::Kind::Instance)
            fail(RuntimeErrorCategory::TypeError,
                 "property access requires an instance", location);
        auto instance = object.as_instance();
        auto field = instance->fields.find(name);
        if (field != instance->fields.end())
            return field->second;
        auto method = instance->klass->methods.find(name);
        if (method != instance->klass->methods.end())
            return Value(make_user_callable(
                *method->second, instance->klass->closure, instance));
        fail(RuntimeErrorCategory::UndefinedName,
             "undefined property '" + name + "'", location);
    }

    Value invoke_operator(const std::shared_ptr<Instance> &instance,
                          const std::string &op,
                          const std::vector<Value> &arguments,
                          SourceLocation location) {
        const std::string key = "@operator:" + op;
        auto method = instance->klass->methods.find(key);
        if (method == instance->klass->methods.end())
            fail(RuntimeErrorCategory::TypeError,
                 "operator '" + op + "' is not defined for " +
                     instance->klass->name,
                 location);
        return make_user_callable(*method->second, instance->klass->closure,
                                  instance)
            ->call(arguments, location);
    }

    Value instantiate(const std::shared_ptr<ClassObject> &klass,
                      const std::vector<Value> &arguments,
                      SourceLocation location) {
        auto instance = std::make_shared<Instance>(klass);
        auto initializer = klass->methods.find("init");
        if (initializer == klass->methods.end()) {
            if (!arguments.empty())
                fail(RuntimeErrorCategory::ArityMismatch,
                     "class without init accepts no arguments", location);
        } else {
            (void)make_user_callable(*initializer->second, klass->closure,
                                     instance)
                ->call(arguments, location);
        }
        return Value(std::move(instance));
    }
    Value literal_value(const LiteralExpression &literal) const {
        switch (literal.kind) {
        case LiteralExpression::Kind::Number:
            return Value(std::get<double>(literal.value));
        case LiteralExpression::Kind::String:
            return Value(std::get<std::string>(literal.value));
        case LiteralExpression::Kind::Boolean:
            return Value(std::get<bool>(literal.value));
        default:
            return Value();
        }
    }
    Value binary_value(const BinaryExpression &binary) {
        if (binary.op == TokenKind::And) {
            Value left = expression_value(*binary.left);
            return Value(left.truthy() &&
                         expression_value(*binary.right).truthy());
        }
        if (binary.op == TokenKind::Or) {
            Value left = expression_value(*binary.left);
            return Value(left.truthy() ||
                         expression_value(*binary.right).truthy());
        }
        Value left = expression_value(*binary.left),
              right = expression_value(*binary.right);
        if (left.kind() == Value::Kind::Instance) {
            const std::string op = operator_name(binary.op);
            if ((op == "==" || op == "!=") &&
                !left.as_instance()->klass->methods.count("@operator:" + op)) {
                const bool equal = right.kind() == Value::Kind::Instance &&
                                   left.as_instance() == right.as_instance();
                return Value(op == "==" ? equal : !equal);
            }
            if (!op.empty()) {
                Value result = invoke_operator(left.as_instance(), op, {right},
                                               binary.location);
                if ((op == "<" || op == "<=" || op == ">" || op == ">=" ||
                     op == "==" || op == "!=") &&
                    result.kind() != Value::Kind::Boolean)
                    fail(RuntimeErrorCategory::TypeError,
                         "comparison overload must return a boolean",
                         binary.location);
                return result;
            }
        }
        if (binary.op == TokenKind::EqualEqual ||
            binary.op == TokenKind::NotEqual)
            return Value(binary.op == TokenKind::EqualEqual
                             ? equal_values(left, right)
                             : !equal_values(left, right));
        if (binary.op == TokenKind::Less || binary.op == TokenKind::LessEqual ||
            binary.op == TokenKind::Greater ||
            binary.op == TokenKind::GreaterEqual) {
            if (left.kind() != Value::Kind::Number ||
                right.kind() != Value::Kind::Number)
                fail(RuntimeErrorCategory::TypeError,
                     "ordering requires numbers", binary.location);
            double a = left.as_number(), b = right.as_number();
            bool result = binary.op == TokenKind::Less        ? a < b
                          : binary.op == TokenKind::LessEqual ? a <= b
                          : binary.op == TokenKind::Greater   ? a > b
                                                              : a >= b;
            return Value(result);
        }
        if (binary.op == TokenKind::Plus &&
            left.kind() == Value::Kind::String &&
            right.kind() == Value::Kind::String)
            return Value(left.as_string() + right.as_string());
        if (left.kind() != Value::Kind::Number ||
            right.kind() != Value::Kind::Number)
            fail(RuntimeErrorCategory::TypeError, "arithmetic requires numbers",
                 binary.location);
        double a = left.as_number(), b = right.as_number();
        if ((binary.op == TokenKind::Slash ||
             binary.op == TokenKind::Percent) &&
            b == 0)
            fail(RuntimeErrorCategory::DivisionByZero, "division by zero",
                 binary.location);
        if (binary.op == TokenKind::Plus)
            return Value(a + b);
        if (binary.op == TokenKind::Minus)
            return Value(a - b);
        if (binary.op == TokenKind::Star)
            return Value(a * b);
        if (binary.op == TokenKind::Slash)
            return Value(a / b);
        return Value(std::fmod(a, b));
    }
    Value indexed(Value &object, const Value &position,
                  SourceLocation location) {
        if (object.kind() != Value::Kind::Array ||
            position.kind() != Value::Kind::Number)
            fail(RuntimeErrorCategory::InvalidIndex,
                 "array index must be a number", location);
        double raw = position.as_number();
        if (!std::isfinite(raw) || std::floor(raw) != raw || raw < 0 ||
            static_cast<std::size_t>(raw) >= object.as_array().size())
            fail(RuntimeErrorCategory::InvalidIndex, "invalid array index",
                 location);
        return object.as_array()[static_cast<std::size_t>(raw)];
    }

    static std::string operator_name(TokenKind kind) {
        switch (kind) {
        case TokenKind::Plus:
            return "+";
        case TokenKind::Minus:
            return "-";
        case TokenKind::Star:
            return "*";
        case TokenKind::Slash:
            return "/";
        case TokenKind::Percent:
            return "%";
        case TokenKind::Less:
            return "<";
        case TokenKind::LessEqual:
            return "<=";
        case TokenKind::Greater:
            return ">";
        case TokenKind::GreaterEqual:
            return ">=";
        case TokenKind::EqualEqual:
            return "==";
        case TokenKind::NotEqual:
            return "!=";
        default:
            return {};
        }
    }
    void set_index(Value &object, const Value &position, const Value &value,
                   SourceLocation location) {
        if (object.kind() != Value::Kind::Array ||
            position.kind() != Value::Kind::Number)
            fail(RuntimeErrorCategory::InvalidIndex,
                 "array index must be a number", location);
        double raw = position.as_number();
        if (!std::isfinite(raw) || std::floor(raw) != raw || raw < 0 ||
            static_cast<std::size_t>(raw) >= object.as_array().size())
            fail(RuntimeErrorCategory::InvalidIndex, "invalid array index",
                 location);
        object.as_array()[static_cast<std::size_t>(raw)] = value;
    }
};

bool equal_values(const Value &left, const Value &right) {
    if (left.kind() != right.kind())
        return false;
    switch (left.kind()) {
    case Value::Kind::Null:
        return true;
    case Value::Kind::Number:
        return left.as_number() == right.as_number();
    case Value::Kind::String:
        return left.as_string() == right.as_string();
    case Value::Kind::Boolean:
        return left.as_boolean() == right.as_boolean();
    case Value::Kind::Function:
        return left.as_callable() == right.as_callable();
    case Value::Kind::Class:
        return left.as_class() == right.as_class();
    case Value::Kind::Instance:
        return left.as_instance() == right.as_instance();
    case Value::Kind::Array:
        if (left.as_array().size() != right.as_array().size())
            return false;
        for (std::size_t i = 0; i < left.as_array().size(); ++i)
            if (!equal_values(left.as_array()[i], right.as_array()[i]))
                return false;
        return true;
    }
    return false;
}

} // namespace

Value::Value() : value_(std::monostate{}) {}
Value::Value(double value) : value_(value) {}
Value::Value(std::string value) : value_(std::move(value)) {}
Value::Value(bool value) : value_(value) {}
Value::Value(Array value) : value_(std::make_shared<Array>(std::move(value))) {}
Value::Value(CallablePtr value) : value_(std::move(value)) {}
Value::Value(std::shared_ptr<ClassObject> value) : value_(std::move(value)) {}
Value::Value(std::shared_ptr<Instance> value) : value_(std::move(value)) {}
Value::Kind Value::kind() const noexcept {
    return static_cast<Kind>(value_.index());
}
bool Value::is_null() const noexcept { return kind() == Kind::Null; }
double Value::as_number() const { return std::get<double>(value_); }
const std::string &Value::as_string() const {
    return std::get<std::string>(value_);
}
bool Value::as_boolean() const { return std::get<bool>(value_); }
const Array &Value::as_array() const { return *std::get<ArrayPtr>(value_); }
Array &Value::as_array() { return *std::get<ArrayPtr>(value_); }
const Value::CallablePtr &Value::as_callable() const {
    return std::get<CallablePtr>(value_);
}
const std::shared_ptr<ClassObject> &Value::as_class() const {
    return std::get<std::shared_ptr<ClassObject>>(value_);
}
const std::shared_ptr<Instance> &Value::as_instance() const {
    return std::get<std::shared_ptr<Instance>>(value_);
}
bool Value::truthy() const noexcept {
    return kind() != Kind::Null && !(kind() == Kind::Boolean && !as_boolean());
}
std::string Value::to_string() const {
    std::ostringstream out;
    switch (kind()) {
    case Kind::Null:
        return "null";
    case Kind::Number:
        out << std::setprecision(15) << as_number();
        return out.str();
    case Kind::String:
        return as_string();
    case Kind::Boolean:
        return as_boolean() ? "true" : "false";
    case Kind::Function:
        return "<function>";
    case Kind::Class:
        return "<class " + as_class()->name + ">";
    case Kind::Instance:
        return "<" + as_instance()->klass->name + " instance>";
    case Kind::Array:
        out << "[";
        for (std::size_t i = 0; i < as_array().size(); ++i) {
            if (i)
                out << ", ";
            out << as_array()[i].to_string();
        }
        out << "]";
        return out.str();
    }
    return "null";
}

RuntimeError::RuntimeError(RuntimeErrorCategory category, std::string message,
                           std::size_t line, std::size_t column)
    : std::runtime_error(diagnostic(std::move(message), line, column)),
      category_(category), line_(line), column_(column) {}

struct Evaluator::State {
    std::shared_ptr<Environment> globals;
    std::ostream *output;
    std::vector<std::shared_ptr<Program>> programs;
    std::vector<std::shared_ptr<Runner>> module_runners;
    ModuleLoader module_loader;
    std::string source_path;
    std::shared_ptr<Runner::ModuleCache> module_cache =
        std::make_shared<Runner::ModuleCache>();
};

Evaluator::Evaluator(std::ostream &output) : state_(std::make_shared<State>()) {
    state_->globals = std::make_shared<Environment>();
    state_->output = &output;
    auto add = [&](const std::string &name, std::size_t arity, auto fn) {
        state_->globals->values[name] =
            Value(std::make_shared<NativeCallable>(arity, fn));
    };
    add("print", 1, [this](const std::vector<Value> &a, SourceLocation) {
        *state_->output << a[0].to_string() << '\n';
        return Value();
    });
    add("length", 1, [](const std::vector<Value> &a, SourceLocation l) {
        if (a[0].kind() == Value::Kind::String)
            return Value(static_cast<double>(a[0].as_string().size()));
        if (a[0].kind() == Value::Kind::Array)
            return Value(static_cast<double>(a[0].as_array().size()));
        throw RuntimeError(RuntimeErrorCategory::TypeError,
                           "length requires a string or array", l.line,
                           l.column);
    });
    add("sum", 1, [](const std::vector<Value> &a, SourceLocation l) {
        if (a[0].kind() != Value::Kind::Array)
            throw RuntimeError(RuntimeErrorCategory::TypeError,
                               "sum requires an array", l.line, l.column);
        double result = 0;
        for (const auto &v : a[0].as_array()) {
            if (v.kind() != Value::Kind::Number)
                throw RuntimeError(RuntimeErrorCategory::TypeError,
                                   "sum requires numeric elements", l.line,
                                   l.column);
            result += v.as_number();
        }
        return Value(result);
    });
    add("min", 1, [](const std::vector<Value> &a, SourceLocation l) {
        if (a[0].kind() != Value::Kind::Array || a[0].as_array().empty())
            throw RuntimeError(RuntimeErrorCategory::InvalidArgument,
                               "min requires a non-empty array", l.line,
                               l.column);
        double r = std::numeric_limits<double>::infinity();
        for (const auto &v : a[0].as_array()) {
            if (v.kind() != Value::Kind::Number)
                throw RuntimeError(RuntimeErrorCategory::TypeError,
                                   "min requires numeric elements", l.line,
                                   l.column);
            r = std::min(r, v.as_number());
        }
        return Value(r);
    });
    add("max", 1, [](const std::vector<Value> &a, SourceLocation l) {
        if (a[0].kind() != Value::Kind::Array || a[0].as_array().empty())
            throw RuntimeError(RuntimeErrorCategory::InvalidArgument,
                               "max requires a non-empty array", l.line,
                               l.column);
        double r = -std::numeric_limits<double>::infinity();
        for (const auto &v : a[0].as_array()) {
            if (v.kind() != Value::Kind::Number)
                throw RuntimeError(RuntimeErrorCategory::TypeError,
                                   "max requires numeric elements", l.line,
                                   l.column);
            r = std::max(r, v.as_number());
        }
        return Value(r);
    });
    add("abs", 1, [](const std::vector<Value> &a, SourceLocation l) {
        if (a[0].kind() != Value::Kind::Number)
            throw RuntimeError(RuntimeErrorCategory::TypeError,
                               "abs requires a number", l.line, l.column);
        return Value(std::fabs(a[0].as_number()));
    });
    add("sqrt", 1, [](const std::vector<Value> &a, SourceLocation l) {
        if (a[0].kind() != Value::Kind::Number || a[0].as_number() < 0)
            throw RuntimeError(RuntimeErrorCategory::InvalidArgument,
                               "sqrt requires a non-negative number", l.line,
                               l.column);
        return Value(std::sqrt(a[0].as_number()));
    });
}
Evaluator::Evaluator() : Evaluator(std::cout) {}
Value Evaluator::evaluate(const Program &program) {
    return Runner(*state_->output, state_->globals, state_->module_loader,
                  state_->source_path, state_->module_cache, &state_->programs,
                  &state_->module_runners)
        .run(program);
}
std::optional<Value> Evaluator::evaluate_repl(Program program) {
    auto retained = std::make_shared<Program>(std::move(program));
    state_->programs.push_back(retained);
    const auto result =
        Runner(*state_->output, state_->globals, state_->module_loader,
               state_->source_path, state_->module_cache, &state_->programs,
               &state_->module_runners)
            .run_repl(*retained);
    return result;
}
Value Evaluator::evaluate(std::string_view source) {
    auto retained = std::make_shared<Program>(parse(source));
    state_->programs.push_back(retained);
    return evaluate(*retained);
}
const Value &Evaluator::lookup(const std::string &name) const {
    auto found = state_->globals->values.find(name);
    if (found == state_->globals->values.end())
        throw std::out_of_range("unknown global name");
    return found->second;
}
void Evaluator::set_module_loader(ModuleLoader loader) {
    state_->module_loader = std::move(loader);
}
void Evaluator::set_source_path(std::string path) {
    state_->source_path = std::move(path);
}

} // namespace abel
