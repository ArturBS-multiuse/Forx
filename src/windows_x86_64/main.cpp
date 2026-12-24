#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "project_manager.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>
#include <io.h>
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

static constexpr const char* VERSION = "1.3.00";

static std::string diagnosticCodeFor(const std::string& message) {
    // Keep this mapping deterministic and category-based. The text is never
    // exposed to users; it is only used internally to select the public code.
    auto has = [&](const std::string& part) { return message.find(part) != std::string::npos; };
    if (has("unexpected character") || has("unknown escape")) return "E001";
    if (has("unterminated string") || has("unterminated block comment")) return "E002";
    if (has("out of range") || has("integer literal") || has("floating-point literal") || has("byte reservation")) return "E003";
    if (has("was not found")) return "E020";
    if (has("return type mismatch")) return "E033";
    if (has("expected ") || has("got token") || has("unsupported source extension") ||
        has("only named functions can be called")) return "E010";
    if (has("module '") || has("import") || has("cannot open source") || has("cyclic module") ||
        has("container module is not imported") || has("File methods require import")) return "E020";
    if (has("duplicate") || has("already declared") || has("unknown variable") || has("unknown function") ||
        has("unknown filesystem function") || has("unknown math function") ||
        has("with contexts overlap")) return "E030";
    if (has("unknown type") || has("reserved") || has("invalid variable type") || has("field access") ||
        has("vartype") || has("has no field") || has("struct field") || has("with requires")) return "E031";
    if (has("return")) return "E033";
    if (has("array") || has("index")) return "E040";
    if (has("pointer") || has("dereference") || has("null")) return "E041";
    if (has("network") || has("TLS") || has("HTTP") || has("WebSocket")) return "E050";
    if (has("static") || has("linker") || has("runtime compilation")) return "E060";
    if (has("output") || has("write")) return "E061";
    if (has("option") || has("command")) return "E070";
    if (has("cannot initialize") || has("cannot assign") || has("expects") || has("type mismatch") ||
        has("requires matching") || has("cannot compare") || has("must be bool") ||
        has("argument count") || has("argument type") || has("callback must") || has("parameter")) return "E032";
    return "E999";
}

struct CompileError : std::runtime_error {
    int line;
    int column;
    std::string code;
    CompileError(const std::string& message, int line = 0, int column = 0)
        : std::runtime_error(message), line(line > 0 ? line : 1), column(column > 0 ? column : 1),
          code(diagnosticCodeFor(message)) {}
};

struct Type {
    std::string base = "void";
    int pointers = 0;
    bool array = false;
    int arrayDepth = 0;
    std::shared_ptr<Type> futureInner = nullptr;

    int dimensions() const { return array ? std::max(1, arrayDepth) : 0; }
    bool operator==(const Type& other) const {
        if (base != other.base || pointers != other.pointers || dimensions() != other.dimensions()) return false;
        if (base == "Future") return futureInner && other.futureInner && *futureInner == *other.futureInner;
        return true;
    }
    bool operator!=(const Type& other) const { return !(*this == other); }
    bool isNumeric() const { return !array && pointers == 0 && (base == "int" || base == "float64"); }
    bool isPointer() const { return pointers > 0 || array; }
    bool isNullable() const {
        return isPointer() || base == "File" || base == "Cont" || base == "ContRun" || base == "Future" || base == "error" ||
               (base != "int" && base != "float64" && base != "bool" && base != "string" && base != "void" && base != "null");
    }
    std::string str() const {
        std::string out;
        for (int i = 0; i < pointers; ++i) out += "*";
        if (base == "Future" && futureInner) out += futureInner->str() + ":promisse";
        else out += base;
        for (int i = 0; i < dimensions(); ++i) out += "[]";
        return out;
    }
};

static bool isKnownTypeName(const std::string& s) {
    return s == "int" || s == "float64" || s == "bool" || s == "string" || s == "void" ||
           s == "File" || s == "any" || s == "error" || s == "Cont" || s == "ContRun" || s == "Future";
}

struct Token {
    std::string text;
    int line = 1;
    int column = 1;
    enum Kind { Identifier, Number, String, Symbol, End } kind = End;
    bool spacedDot = false;
};

class Lexer {
public:
    explicit Lexer(std::string source) : source_(std::move(source)) {}

    std::vector<Token> scan() {
        std::vector<Token> tokens;
        while (!atEnd()) {
            skipWhitespaceAndComments();
            if (atEnd()) break;
            const int line = line_, column = column_;
            char c = peek();
            if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
                std::string text;
                while (!atEnd() && (std::isalnum(static_cast<unsigned char>(peek())) || peek() == '_'))
                    text += advance();
                tokens.push_back({text, line, column, Token::Identifier});
            } else if (std::isdigit(static_cast<unsigned char>(c))) {
                std::string text;
                while (!atEnd() && std::isdigit(static_cast<unsigned char>(peek()))) text += advance();
                if (!atEnd() && peek() == '.' && std::isdigit(static_cast<unsigned char>(peekNext()))) {
                    text += advance();
                    while (!atEnd() && std::isdigit(static_cast<unsigned char>(peek()))) text += advance();
                }
                tokens.push_back({text, line, column, Token::Number});
            } else if (c == '"' || c == '\'') {
                const char quote = advance();
                std::string value;
                bool closed = false;
                while (!atEnd()) {
                    char ch = advance();
                    if (ch == quote) { closed = true; break; }
                    if (ch == '\\') {
                        if (atEnd()) break;
                        char esc = advance();
                        switch (esc) {
                            case 'n': value += '\n'; break;
                            case 'r': value += '\r'; break;
                            case 't': value += '\t'; break;
                            case '0': value += '\0'; break;
                            case '\\': value += '\\'; break;
                            case '"': value += '"'; break;
                            case '\'': value += '\''; break;
                            default: fail("unknown escape sequence \\" + std::string(1, esc), line, column);
                        }
                    } else {
                        value += ch;
                    }
                }
                if (!closed) fail("unterminated string literal", line, column);
                tokens.push_back({value, line, column, Token::String});
            } else {
                static const std::vector<std::string> operators = {
                    "++", "--", "+=", "-=", "*=", "/=", "==", "!=", "<=", ">=", "&&", "||", "->"
                };
                bool matched = false;
                for (const auto& op : operators) {
                    if (source_.compare(pos_, op.size(), op) == 0) {
                        for (size_t i = 0; i < op.size(); ++i) advance();
                        tokens.push_back({op, line, column, Token::Symbol});
                        matched = true;
                        break;
                    }
                }
                if (!matched) {
                    const std::string symbols = "{}()[];,.:+-*/%=&!<>@";
                    if (symbols.find(c) == std::string::npos)
                        fail("unexpected character '" + std::string(1, c) + "'", line, column);
                    const char symbol = advance();
                    Token token{std::string(1, symbol), line, column, Token::Symbol};
                    if (symbol == '.') {
                        const bool before = pos_ >= 2 && std::isspace(static_cast<unsigned char>(source_[pos_ - 2]));
                        const bool after = pos_ < source_.size() && std::isspace(static_cast<unsigned char>(source_[pos_]));
                        token.spacedDot = before && after;
                    }
                    tokens.push_back(std::move(token));
                }
            }
        }
        tokens.push_back({"<eof>", line_, column_, Token::End});
        return tokens;
    }

private:
    std::string source_;
    size_t pos_ = 0;
    int line_ = 1;
    int column_ = 1;

    bool atEnd() const { return pos_ >= source_.size(); }
    char peek() const { return atEnd() ? '\0' : source_[pos_]; }
    char peekNext() const { return pos_ + 1 >= source_.size() ? '\0' : source_[pos_ + 1]; }
    char advance() {
        char c = source_[pos_++];
        if (c == '\n') { ++line_; column_ = 1; }
        else ++column_;
        return c;
    }
    void skipWhitespaceAndComments() {
        for (;;) {
            while (!atEnd() && std::isspace(static_cast<unsigned char>(peek()))) advance();
            if (!atEnd() && peek() == '/' && peekNext() == '/') {
                while (!atEnd() && peek() != '\n') advance();
                continue;
            }
            if (!atEnd() && peek() == '/' && peekNext() == '*') {
                const int commentLine = line_, commentColumn = column_;
                advance(); advance();
                bool closed = false;
                while (!atEnd()) {
                    if (peek() == '*' && peekNext() == '/') {
                        advance(); advance();
                        closed = true;
                        break;
                    }
                    advance();
                }
                if (!closed) fail("unterminated block comment; expected '*/'", commentLine, commentColumn);
                continue;
            }
            break;
        }
    }
    [[noreturn]] void fail(const std::string& message, int line, int column) const {
        throw CompileError(message, line, column);
    }
};

struct Expr;
struct Stmt;
using ExprPtr = std::shared_ptr<Expr>;
using StmtPtr = std::shared_ptr<Stmt>;

struct Expr {
    enum Kind { IntLiteral, FloatLiteral, StringLiteral, BoolLiteral, ErrorCode, Name, Lambda, Unary, Await, Binary, Call, Index, Member } kind;
    std::string text;
    int64_t intValue = 0;
    double floatValue = 0.0;
    bool boolValue = false;
    bool implicitAddress = false;
    bool dereferenceSyntax = false;
    ExprPtr left, right;
    std::vector<ExprPtr> args;
    Type type;
    int symbol = -1;
    size_t memberOffset = 0;
    std::string resolvedName;
    int line = 1, column = 1;
};

struct CompareArm {
    ExprPtr value;
    bool noone = false;
    std::vector<StmtPtr> body;
    std::vector<int> scopeSymbols;
};

struct Stmt {
    enum Kind { Block, VarDecl, AliasDecl, TypeAliasDecl, Assign, Inc, ExprStmt, Return, If, While, For,
                Break, Continue, Defer, Trash, With, Try, Compare, When } kind;
    std::string name;
    std::string op;
    Type declaredType;
    bool hasDeclaredType = false;
    int64_t requestedStorageBytes = 0;
    ExprPtr maskExpr;
    int maskInputSymbol = -1;
    bool boxAnyReturn = false;
    int symbol = -1;
    int withSymbol = -1;
    int tryHandlerSymbol = -1;
    int catchSymbol = -1;
    int compareSymbol = -1;
    int whenSymbol = -1;
    int whenValueSymbol = -1;
    int whenContextSymbol = -1;
    Type whenResultType;
    std::vector<int> whenCaptures, whenLocalSymbols, whenScopeSymbols;
    ExprPtr expr, expr2;
    StmtPtr init, step;
    std::vector<StmtPtr> body, elseBody;
    std::vector<CompareArm> compareArms;
    std::vector<int> scopeSymbols, elseScopeSymbols, bodyScopeSymbols;
    int line = 1, column = 1;
};

struct ImportName {
    std::string name;
    std::string alias;
};

struct ImportDecl {
    std::string path;
    std::string alias;
    std::vector<ImportName> names;
    bool fromImport = false;
    int line = 1, column = 1;
};

struct Parameter {
    std::string name;
    Type type;
    int symbol = -1;
};

struct Function;
struct StructField { std::string name; Type type; size_t offset = 0; int line = 1, column = 1; };
struct StructDef {
    std::string name;
    std::vector<StructField> fields;
    std::vector<std::shared_ptr<Function>> methods;
    int line = 1, column = 1;
};

struct Function {
    std::string name;
    std::string module;
    std::vector<Parameter> params;
    Type returnType{"$unknown", 0};
    bool explicitReturnType = false;
    bool hasValueReturn = false;
    bool isExtern = false;
    bool isAsync = false;
    std::string methodOwner;
    std::string externalSymbol;
    std::vector<StmtPtr> body;
    std::vector<int> symbols;
    int line = 1, column = 1;
};

struct Program {
    fs::path path;
    std::string module;
    std::vector<ImportDecl> imports;
    std::vector<StructDef> structs;
    std::vector<std::shared_ptr<Function>> functions;
    std::vector<StmtPtr> statements;
};

class Parser {
public:
    Parser(std::vector<Token> tokens, fs::path path, std::string module)
        : tokens_(std::move(tokens)), path_(std::move(path)), module_(std::move(module)) {}

    Program parse() {
        Program p;
        p.path = path_;
        p.module = module_;
        while (!checkEnd()) {
            if (match("from")) {
                const Token start = previous();
                ImportDecl imp;
                imp.path = parseImportPath();
                imp.fromImport = true;
                imp.line = start.line;
                imp.column = start.column;
                consume("import", "expected 'import' after module path");
                do {
                    if (!checkKind(Token::Identifier)) error("expected a function name after 'from ... import'");
                    ImportName item;
                    item.name = advance().text;
                    if (match("as")) {
                        if (!checkKind(Token::Identifier)) error("expected an alias name after 'as'");
                        item.alias = advance().text;
                    }
                    imp.names.push_back(std::move(item));
                } while (match(","));
                consumeImportTerminator();
                p.imports.push_back(std::move(imp));
            } else if (match("import")) {
                const Token start = previous();
                ImportDecl imp;
                imp.path = parseImportPath();
                imp.line = start.line;
                imp.column = start.column;
                if (match("as")) {
                    if (!checkKind(Token::Identifier)) error("expected an alias name after 'as'");
                    imp.alias = advance().text;
                }
                consumeImportTerminator();
                p.imports.push_back(std::move(imp));
            } else if (match("type")) {
                p.statements.push_back(parseTypeAlias(previous()));
            } else if (match("struct")) {
                auto definition = parseStruct(previous());
                for (const auto& method : definition.methods) p.functions.push_back(method);
                p.structs.push_back(std::move(definition));
            } else if (match("extern")) {
                consume("func", "expected 'func' after 'extern'");
                p.functions.push_back(parseFunction(previous(), true));
            } else if (match("async")) {
                const Token asyncStart = previous();
                consume("func", "expected 'func' after 'async'");
                p.functions.push_back(parseFunction(asyncStart, false, true));
            } else if (match("func")) {
                p.functions.push_back(parseFunction(previous()));
            } else {
                p.statements.push_back(parseStatement());
            }
        }
        for (const auto& lambda : anonymousFunctions_) p.functions.push_back(lambda);
        return p;
    }

private:
    std::vector<Token> tokens_;
    fs::path path_;
    std::string module_;
    size_t current_ = 0;
    size_t nextLambdaId_ = 0;
    std::vector<std::shared_ptr<Function>> anonymousFunctions_;

    const Token& peek() const { return tokens_[current_]; }
    const Token& previous() const { return tokens_[current_ - 1]; }
    bool checkEnd() const { return peek().kind == Token::End; }
    bool check(const std::string& s) const { return peek().kind != Token::String && peek().kind != Token::Number && peek().text == s; }
    bool checkKind(Token::Kind k) const { return peek().kind == k; }
    const Token& advance() { if (!checkEnd()) ++current_; return previous(); }
    bool match(const std::string& s) { if (!check(s)) return false; advance(); return true; }
    const Token& consume(const std::string& s, const std::string& message) {
        if (check(s)) return advance();
        error(message);
    }
    [[noreturn]] void error(const std::string& message) const {
        throw CompileError(message, peek().line, peek().column);
    }

    std::string parseImportPath() {
        if (checkKind(Token::String)) return advance().text;
        if (!checkKind(Token::Identifier)) error("expected a quoted path or module name");
        std::string path = advance().text;
        while (check(".") || check("/")) {
            const std::string separator = advance().text;
            if (!checkKind(Token::Identifier)) error("expected a path component after '" + separator + "'");
            path += separator + advance().text;
        }
        return path;
    }

    void consumeImportTerminator() {
        if (match(";")) return;
        if (checkEnd() || peek().line > previous().line) return;
        error("expected ';' or a new line after import");
    }

    Type parseType(ExprPtr* maskExpr = nullptr) {
        Type t;
        while (match("*")) ++t.pointers;
        if (!checkKind(Token::Identifier)) error("expected a type name");
        t.base = advance().text;
        if (t.base == "vartype")
            throw CompileError("vartype is only valid in a vartype declaration", previous().line, previous().column);
        if (t.base == "Future") {
            consume("<", "expected '<' after Future");
            Type inner = parseType();
            consume(">", "expected '>' after Future result type");
            if (inner.base == "Future") error("nested Future types are not supported");
            t.futureInner = std::make_shared<Type>(std::move(inner));
        }
        while (match("[")) {
            consume("]", "expected ']' after array type");
            t.array = true;
            ++t.arrayDepth;
        }
        if (match(":")) {
            if (match("promisse") || match("promise")) {
                if (t.base == "Future") error("nested promises are not supported");
                Type resultType = std::move(t);
                t = Type{"Future", 0};
                t.futureInner = std::make_shared<Type>(std::move(resultType));
            } else if (maskExpr) {
                *maskExpr = parseExpression();
            } else {
                error("expected 'promise' or 'promisse' after ':' in promise type");
            }
        }
        return t;
    }

    StmtPtr parseTypeAlias(const Token& start) {
        if (!checkKind(Token::Identifier)) error("expected a name after 'type'");
        auto alias = std::make_shared<Stmt>();
        alias->kind = Stmt::TypeAliasDecl;
        alias->name = advance().text;
        alias->line = start.line;
        alias->column = start.column;
        consume("=", "expected '=' in type declaration");
        alias->declaredType = parseType();
        alias->hasDeclaredType = true;
        consume(";", "expected ';' after type declaration");
        return alias;
    }

    StructDef parseStruct(const Token& start) {
        if (!checkKind(Token::Identifier)) error("expected struct name");
        StructDef def; def.name = advance().text; def.line = start.line; def.column = start.column;
        consume("{", "expected '{' after struct name");
        auto addMethod = [&](const Token& methodStart, bool isAsync) {
            auto method = parseFunction(methodStart, false, isAsync);
            method->methodOwner = def.name;
            Parameter selfParameter;
            selfParameter.name = "self";
            selfParameter.type.base = def.name;
            method->params.insert(method->params.begin(), std::move(selfParameter));
            def.methods.push_back(std::move(method));
            match(";");
        };
        while (!check("}") && !checkEnd()) {
            if (match("async")) {
                Token methodStart = previous();
                consume("func", "expected 'func' after 'async' in struct method");
                addMethod(methodStart, true);
                continue;
            }
            if (match("func")) {
                addMethod(previous(), false);
                continue;
            }
            if (!checkKind(Token::Identifier)) error("expected a struct field or method");
            Token field = advance();
            StructField f; f.name = field.text; f.line = field.line; f.column = field.column;
            f.type = parseType();
            if (f.type.base == "Future") error("struct fields cannot contain promise handles");
            if (f.type.base == "void" && !f.type.array && f.type.pointers == 0) error("struct fields cannot have type void");
            consume(";", "expected ';' after struct field");
            def.fields.push_back(std::move(f));
        }
        consume("}", "expected '}' after struct definition");
        return def;
    }

    std::shared_ptr<Function> parseFunction(const Token& start, bool isExtern = false, bool isAsync = false) {
        if (!checkKind(Token::Identifier)) error("expected function name");
        auto fn = std::make_shared<Function>();
        fn->name = advance().text;
        fn->module = module_;
        fn->line = start.line;
        fn->column = start.column;
        fn->isAsync = isAsync;
        consume("(", "expected '(' after function name");
        if (!check(")")) {
            do {
                if (!checkKind(Token::Identifier)) error("expected parameter name");
                Parameter p;
                p.name = advance().text;
                p.type = parseType();
                if (p.type.base == "void" && p.type.pointers == 0) error("a parameter cannot have type void");
                fn->params.push_back(std::move(p));
            } while (match(","));
        }
        consume(")", "expected ')' after parameters");
        if (checkKind(Token::Identifier) || check("*")) {
            fn->returnType = parseType();
            fn->explicitReturnType = true;
        }
        if (isExtern) {
            if (!fn->explicitReturnType) error("external functions require an explicit return type");
            fn->isExtern = true;
            std::string moduleName = fn->module;
            std::string symbol = "forx_";
            for (unsigned char c : moduleName) symbol += (std::isalnum(c) || c == '_') ? static_cast<char>(c) : '_';
            if (!moduleName.empty()) symbol += "_";
            for (unsigned char c : fn->name) symbol += (std::isalnum(c) || c == '_') ? static_cast<char>(c) : '_';
            fn->externalSymbol = symbol;
            consume(";", "expected ';' after external function declaration");
            return fn;
        }
        consume("{", "expected '{' before function body");
        while (!check("}") && !checkEnd()) fn->body.push_back(parseStatement());
        consume("}", "expected '}' after function body");
        return fn;
    }

    StmtPtr makeStmt(Stmt::Kind kind, const Token& t) {
        auto s = std::make_shared<Stmt>();
        s->kind = kind;
        s->line = t.line;
        s->column = t.column;
        return s;
    }

    StmtPtr parseBlock() {
        Token start = consume("{", "expected '{'");
        auto s = makeStmt(Stmt::Block, start);
        while (!check("}") && !checkEnd()) s->body.push_back(parseStatement());
        consume("}", "expected '}' after block");
        return s;
    }

    StmtPtr parseWith(const Token& start) {
        auto s = makeStmt(Stmt::With, start);
        s->expr = parseExpression();
        if (match("as")) {
            if (!checkKind(Token::Identifier)) error("expected an alias name after 'as' in with statement");
            s->name = advance().text;
        }
        if (!check("{")) error("expected '{' after with expression");
        s->body = parseBlock()->body;
        return s;
    }

    StmtPtr parseWhen(const Token& start) {
        auto s = makeStmt(Stmt::When, start);
        s->expr = parseExpression();
        auto block = parseBlock();
        s->body = std::move(block->body);
        return s;
    }

    StmtPtr parseTry(const Token& start) {
        auto s = makeStmt(Stmt::Try, start);
        if (match("with")) {
            s->init = parseWith(previous());
        } else {
            auto block = parseBlock();
            s->body = block->body;
        }
        consume("catch", "expected 'catch error as name' after try block");
        consume("error", "expected 'error' after catch");
        consume("as", "expected 'as' after catch error");
        if (!checkKind(Token::Identifier)) error("expected a catch variable name");
        s->name = advance().text;
        auto catchBlock = parseBlock();
        s->elseBody = catchBlock->body;
        return s;
    }

    StmtPtr parseCompare(const Token& start) {
        auto s = makeStmt(Stmt::Compare, start);
        s->expr = parseExpression();
        consume("{", "expected '{' after compare expression");
        while (!check("}") && !checkEnd()) {
            CompareArm arm;
            if (match("noone")) {
                arm.noone = true;
            } else {
                arm.value = parseExpression();
            }
            consume("->", "expected '->' after compare case");
            auto block = parseBlock();
            arm.body = block->body;
            match(";");
            s->compareArms.push_back(std::move(arm));
        }
        consume("}", "expected '}' after compare cases");
        if (s->compareArms.empty()) error("compare requires at least one case");
        return s;
    }

    StmtPtr parseStatement() {
        if (match("{")) {
            --current_;
            return parseBlock();
        }
        if (match("var")) return parseVar(previous(), true);
        if (match("defer")) {
            Token t = previous();
            auto s = makeStmt(Stmt::Defer, t);
            s->expr = parseExpression();
            consume(";", "expected ';' after defer statement");
            return s;
        }
        if (match("trash")) {
            Token t = previous();
            auto s = makeStmt(Stmt::Trash, t);
            s->expr = parseExpression();
            consume(";", "expected ';' after trash statement");
            return s;
        }
        if (match("break")) {
            Token t = previous();
            auto s = makeStmt(Stmt::Break, t);
            consume(";", "expected ';' after break");
            return s;
        }
        if (match("continue")) {
            Token t = previous();
            auto s = makeStmt(Stmt::Continue, t);
            consume(";", "expected ';' after continue");
            return s;
        }
        if (match("try")) return parseTry(previous());
        if (match("compare")) return parseCompare(previous());
        if (match("when")) return parseWhen(previous());
        if (match("return")) {
            Token t = previous();
            auto s = makeStmt(Stmt::Return, t);
            if (!check(";") && !check("}")) s->expr = parseExpression();
            consume(";", "expected ';' after return");
            return s;
        }
        if (match("if")) return parseIf(previous());
        if (match("while")) return parseWhile(previous());
        if (match("for")) return parseFor(previous());
        if (match("with")) return parseWith(previous());
        return parseSimpleStatement(true);
    }

    StmtPtr parseVar(const Token& start, bool consumeSemicolon) {
        if (!checkKind(Token::Identifier)) error("expected variable name after 'var'");
        auto s = makeStmt(Stmt::VarDecl, start);
        s->name = advance().text;
        if (match("vartype")) {
            s->kind = Stmt::TypeAliasDecl;
            consume("=", "expected '=' in vartype declaration");
            s->declaredType = parseType(&s->maskExpr);
            s->hasDeclaredType = true;
            if (consumeSemicolon) consume(";", "expected ';' after vartype declaration");
            return s;
        }
        if (match("as")) {
            if (!checkKind(Token::Identifier)) error("expected an existing variable name after 'as'");
            s->kind = Stmt::AliasDecl;
            s->op = advance().text;
            if (consumeSemicolon) consume(";", "expected ';' after variable alias");
            return s;
        }
        if (checkKind(Token::Identifier) || check("*") || check("[")) {
            s->declaredType = parseType(&s->maskExpr);
            s->hasDeclaredType = true;
            if (s->declaredType.base == "void" && s->declaredType.pointers == 0)
                error("a variable cannot have type void");
        }
        if (match("=")) {
            if (match("@")) {
                const Token at = previous();
                if (!checkKind(Token::Number))
                    error("expected an integer byte count after '@'; use @12");
                const Token sizeToken = advance();
                if (sizeToken.text.find('.') != std::string::npos)
                    throw CompileError("byte reservation must be an integer literal", sizeToken.line, sizeToken.column);
                try {
                    const long long bytes = std::stoll(sizeToken.text);
                    if (bytes < 8)
                        throw CompileError("byte reservation must be at least 8 bytes", at.line, at.column);
                    if (bytes > 1048576)
                        throw CompileError("byte reservation is out of range (maximum is 1048576 bytes)", at.line, at.column);
                    s->requestedStorageBytes = static_cast<int64_t>(bytes);
                } catch (const std::out_of_range&) {
                    throw CompileError("byte reservation is out of range", sizeToken.line, sizeToken.column);
                } catch (const std::invalid_argument&) {
                    throw CompileError("byte reservation must be an integer literal", sizeToken.line, sizeToken.column);
                }
            } else {
                s->expr = parseExpression();
            }
        }
        else if (!s->hasDeclaredType) error("expected a type or an initializer for variable '" + s->name + "'");
        if (consumeSemicolon) consume(";", "expected ';' after variable declaration");
        return s;
    }

    StmtPtr parseIf(const Token& start) {
        auto s = makeStmt(Stmt::If, start);
        s->expr = parseExpression();
        consume("{", "expected '{' after if condition");
        --current_;
        s->body = parseBlock()->body;
        if (match("else")) {
            if (match("if")) {
                s->elseBody.push_back(parseIf(previous()));
            } else {
                consume("{", "expected '{' after else");
                --current_;
                s->elseBody = parseBlock()->body;
            }
        }
        return s;
    }

    StmtPtr parseWhile(const Token& start) {
        auto s = makeStmt(Stmt::While, start);
        s->expr = parseExpression();
        consume("{", "expected '{' after while condition");
        --current_;
        s->body = parseBlock()->body;
        return s;
    }

    StmtPtr parseFor(const Token& start) {
        auto s = makeStmt(Stmt::For, start);
        const bool parenthesized = match("(");
        s->init = parseSimpleStatement(false);
        consume(";", "expected ';' after for initializer");
        s->expr = parseExpression();
        consume(";", "expected ';' after for condition");
        s->step = parseSimpleStatement(false);
        if (parenthesized) consume(")", "expected ')' after for clauses");
        // A for header has exactly two separators; no trailing semicolon is accepted.
        consume("{", "expected '{' before for body");
        --current_;
        s->body = parseBlock()->body;
        return s;
    }

    StmtPtr parseSimpleStatement(bool consumeSemicolon) {
        if (match("var")) return parseVar(previous(), consumeSemicolon);
        Token start = peek();
        ExprPtr lhs = parseExpression();
        if (match("=") || match("+=") || match("-=") || match("*=") || match("/=")) {
            std::string op = previous().text;
            auto s = makeStmt(Stmt::Assign, start);
            s->expr = lhs;
            s->op = op;
            s->expr2 = parseExpression();
            if (consumeSemicolon) consume(";", "expected ';' after assignment");
            return s;
        }
        if (match("++") || match("--")) {
            auto s = makeStmt(Stmt::Inc, start);
            s->expr = lhs;
            s->op = previous().text;
            if (consumeSemicolon) consume(";", "expected ';' after increment");
            return s;
        }
        auto s = makeStmt(Stmt::ExprStmt, start);
        s->expr = lhs;
        if (consumeSemicolon) consume(";", "expected ';' after expression");
        return s;
    }

    ExprPtr expression(Expr::Kind kind, const Token& t, ExprPtr left = {}, ExprPtr right = {}) {
        auto e = std::make_shared<Expr>();
        e->kind = kind;
        e->left = std::move(left);
        e->right = std::move(right);
        e->line = t.line;
        e->column = t.column;
        return e;
    }

    ExprPtr parseExpression() { return parseOr(); }
    ExprPtr parseOr() {
        ExprPtr e = parseAnd();
        while (match("||")) { Token op = previous(); e = makeBinary(op, e, parseAnd()); }
        return e;
    }
    ExprPtr parseAnd() {
        ExprPtr e = parseEquality();
        while (match("&&")) { Token op = previous(); e = makeBinary(op, e, parseEquality()); }
        return e;
    }
    ExprPtr parseEquality() {
        ExprPtr e = parseComparison();
        while (match("==") || match("!=")) {
            Token op = previous(); e = makeBinary(op, e, parseComparison());
        }
        return e;
    }
    ExprPtr parseComparison() {
        ExprPtr e = parseAdd();
        while (match("<") || match("<=") || match(">") || match(">=")) {
            Token op = previous(); e = makeBinary(op, e, parseAdd());
        }
        return e;
    }
    ExprPtr parseAdd() {
        ExprPtr e = parseMultiply();
        while (match("+") || match("-")) { Token op = previous(); e = makeBinary(op, e, parseMultiply()); }
        return e;
    }
    ExprPtr parseMultiply() {
        ExprPtr e = parseUnary();
        while (match("*") || match("/") || match("%")) { Token op = previous(); e = makeBinary(op, e, parseUnary()); }
        return e;
    }
    ExprPtr parseUnary() {
        if (match("await")) {
            Token op = previous();
            return expression(Expr::Await, op, parseUnary());
        }
        if (match("!") || match("-") || match("+") || match("&") || match("*")) {
            Token op = previous();
            auto e = expression(Expr::Unary, op, parseUnary());
            e->text = op.text;
            return e;
        }
        return parsePostfix();
    }
    ExprPtr parsePostfix() {
        ExprPtr e = parsePrimary();
        for (;;) {
            if (check("[") && e->kind == Expr::Name && e->text.find('.') != std::string::npos) {
                std::vector<std::string> parts;
                std::stringstream ss(e->text); std::string part;
                while (std::getline(ss, part, '.')) parts.push_back(part);
                if (parts.size() >= 2) {
                    ExprPtr base = expression(Expr::Name, Token{parts.front(), e->line, e->column, Token::Identifier});
                    base->text = parts.front();
                    for (size_t i = 1; i < parts.size(); ++i) {
                        auto member = expression(Expr::Member, Token{parts[i], e->line, e->column, Token::Identifier}, base);
                        member->text = parts[i]; base = member;
                    }
                    e = base;
                }
            }
            if (match("[")) {
                Token start = previous();
                ExprPtr idx = parseExpression();
                consume("]", "expected ']' after array index");
                e = expression(Expr::Index, start, e, idx);
                continue;
            }
            if (match(".")) {
                Token memberToken = previous();
                if (!checkKind(Token::Identifier)) error("expected member name after '.'");
                Token memberName = advance();
                if (e->kind == Expr::Name) {
                    e->text += "." + memberName.text;
                } else {
                    e = expression(Expr::Member, memberToken, e);
                    e->text = memberName.text;
                }
                continue;
            }
            if (match("(")) {
                Token start = previous();
                auto call = expression(Expr::Call, start, e);
                if (!check(")")) {
                    do { call->args.push_back(parseExpression()); } while (match(","));
                }
                consume(")", "expected ')' after call arguments");
                e = call;
                continue;
            }
            break;
        }
        // Dotted non-call names are field accesses; dotted calls remain module-qualified names.
        if (e->kind == Expr::Name) {
            const auto dot = e->text.find('.');
            if (dot != std::string::npos) {
                std::vector<std::string> parts;
                std::stringstream ss(e->text); std::string part;
                while (std::getline(ss, part, '.')) parts.push_back(part);
                if (parts.size() >= 2) {
                    ExprPtr base = expression(Expr::Name, Token{parts.front(), e->line, e->column, Token::Identifier});
                    base->text = parts.front();
                    for (size_t i = 1; i < parts.size(); ++i) {
                        auto member = expression(Expr::Member, Token{parts[i], e->line, e->column, Token::Identifier}, base);
                        member->text = parts[i]; base = member;
                    }
                    e = base;
                }
            }
        }
        return e;
    }
    std::shared_ptr<Function> parseLambda(const Token& start) {
        auto fn = std::make_shared<Function>();
        fn->name = "__lambda_" + std::to_string(nextLambdaId_++);
        fn->module = module_;
        fn->line = start.line;
        fn->column = start.column;
        consume("(", "expected '(' after func in anonymous callback");
        if (!check(")")) error("anonymous callbacks in this beta cannot have parameters");
        consume(")", "expected ')' after anonymous callback parameters");
        consume("{", "expected '{' before anonymous callback body");
        while (!check("}") && !checkEnd()) fn->body.push_back(parseStatement());
        consume("}", "expected '}' after anonymous callback body");
        anonymousFunctions_.push_back(fn);
        return fn;
    }

    ExprPtr parsePrimary() {
        Token t = peek();
        if (match("func")) {
            auto fn = parseLambda(t);
            auto e = expression(Expr::Lambda, t);
            e->resolvedName = fn->module.empty() ? fn->name : fn->module + "." + fn->name;
            return e;
        }
        if (match("true") || match("false")) {
            auto e = expression(Expr::BoolLiteral, t);
            e->boolValue = t.text == "true";
            return e;
        }
        if (checkKind(Token::Number)) {
            advance();
            if (t.text.find('.') != std::string::npos) {
                auto e = expression(Expr::FloatLiteral, t);
                try { e->floatValue = std::stod(t.text); }
                catch (...) { throw CompileError("floating-point literal is out of range", t.line, t.column); }
                return e;
            }
            auto e = expression(Expr::IntLiteral, t);
            try { e->intValue = std::stoll(t.text); }
            catch (...) { throw CompileError("integer literal is out of range", t.line, t.column); }
            return e;
        }
        if (checkKind(Token::String)) {
            advance();
            auto e = expression(Expr::StringLiteral, t);
            e->text = t.text;
            return e;
        }
        if (checkKind(Token::Identifier)) {
            advance();
            if (t.text.size() == 4 && t.text[0] == 'E' &&
                std::isdigit(static_cast<unsigned char>(t.text[1])) &&
                std::isdigit(static_cast<unsigned char>(t.text[2])) &&
                std::isdigit(static_cast<unsigned char>(t.text[3]))) {
                auto e = expression(Expr::ErrorCode, t);
                e->intValue = std::stoi(t.text.substr(1));
                e->text = t.text;
                return e;
            }
            auto e = expression(Expr::Name, t);
            e->text = t.text;
            return e;
        }
        if (match("(")) {
            ExprPtr e = parseExpression();
            consume(")", "expected ')' after expression");
            return e;
        }
        error("expected an expression, got token [" + peek().text + "]");
    }
    ExprPtr makeBinary(const Token& op, ExprPtr left, ExprPtr right) {
        auto e = expression(Expr::Binary, op, std::move(left), std::move(right));
        e->text = op.text;
        return e;
    }
};

struct LoadedProject {
    std::vector<std::shared_ptr<Program>> ordered; // dependencies before dependants
    std::shared_ptr<Program> root;
    std::unordered_map<std::string, std::unordered_set<std::string>> selectiveImports;
    std::unordered_set<std::string> fullImports;
    std::unordered_map<std::string, std::string> symbolAliases;
    std::unordered_map<std::string, std::string> namespaceAliases;
    bool stdImported = false;
    std::unordered_set<std::string> stdFunctions;
    bool arrayImported = false;
    bool containerImported = false;
    bool containerUsed = false;
    bool netImported = false;
    bool httpImported = false;
    bool fsImported = false;
    bool timeImported = false;
    bool stringImported = false;
    bool strImported = false;
    bool stringRegexImported = false;
};

class ProjectLoader {
public:
    LoadedProject load(const fs::path& rootPath) {
        projectRoot_ = fs::absolute(rootPath).parent_path();
        if (const char *configured = std::getenv("FX_MODULES")) {
            std::stringstream paths(configured);
            std::string item;
#if defined(_WIN32)
            while (std::getline(paths, item, ';')) if (!item.empty()) moduleSearchPaths_.push_back(fs::path(item));
#else
            while (std::getline(paths, item, ':')) if (!item.empty()) moduleSearchPaths_.push_back(fs::path(item));
#endif
        }
        project_.root = loadFile(fs::absolute(rootPath), "", true);
        return project_;
    }

private:
    LoadedProject project_;
    std::unordered_map<std::string, std::shared_ptr<Program>> cache_;
    std::unordered_set<std::string> visiting_;
    fs::path projectRoot_;
    std::vector<fs::path> moduleSearchPaths_;

    std::shared_ptr<Program> loadFile(const fs::path& path, const std::string& module, bool isRoot) {
        const std::string key = fs::weakly_canonical(path).string();
        if (cache_.count(key)) return cache_[key];
        if (visiting_.count(key)) throw CompileError("cyclic module import involving '" + path.string() + "'");
        std::ifstream in(path, std::ios::binary);
        if (!in) throw CompileError("cannot open source file '" + path.string() + "'");
        std::ostringstream contents;
        contents << in.rdbuf();
        Lexer lexer(contents.str());
        Parser parser(lexer.scan(), path, module);
        auto program = std::make_shared<Program>(parser.parse());
        cache_[key] = program;
        visiting_.insert(key);

        for (const auto& imp : program->imports) {
            const auto addFunctionImports = [&](const std::string& moduleName) {
                for (const auto& item : imp.names) {
                    const std::string localName = item.alias.empty() ? item.name : item.alias;
                    project_.symbolAliases[localName] = moduleName + "." + item.name;
                    project_.selectiveImports[moduleName].insert(item.name);
                }
            };

            // Builtin modules are resolved by the compiler and native runtime,
            // but participate in the same alias and from-import syntax.
            if (imp.path == "fs" || imp.path.rfind("fs/", 0) == 0) {
                project_.fsImported = true;
                if (imp.path == "fs") {
                    if (imp.fromImport) {
                        for (const auto& item : imp.names) {
                            if (item.name != "open")
                                throw CompileError("only fs.open can be imported from the filesystem module", imp.line, imp.column);
                            project_.symbolAliases[item.alias.empty() ? item.name : item.alias] = "fs.open";
                        }
                    } else if (!imp.alias.empty()) {
                        project_.namespaceAliases[imp.alias] = "fs";
                    }
                } else if (!imp.alias.empty()) {
                    const std::string method = imp.path.substr(3);
                    if (method != "open") throw CompileError("only fs/open can be imported as a function alias", imp.line, imp.column);
                    project_.symbolAliases[imp.alias] = "fs.open";
                }
                continue;
            }
            if (imp.path == "std" || imp.path.rfind("std/", 0) == 0) {
                project_.stdImported = true;
                if (imp.path == "std") {
                    if (imp.fromImport) {
                        for (const auto& item : imp.names) {
                            project_.stdFunctions.insert(item.name);
                            project_.symbolAliases[item.alias.empty() ? item.name : item.alias] = "std." + item.name;
                        }
                    } else {
                        project_.stdFunctions.insert({"print", "println", "printf", "breakline", "cursor", "setcursor", "cursormax", "scanint", "scanfloat", "scanstr", "scanstring", "log"});
                        if (!imp.alias.empty()) project_.namespaceAliases[imp.alias] = "std";
                    }
                } else {
                    const std::string function = imp.path.substr(4);
                    project_.stdFunctions.insert(function);
                    if (!imp.alias.empty()) project_.symbolAliases[imp.alias] = "std." + function;
                }
                continue;
            }
            if (imp.path == "str") {
                project_.strImported = true;
                const std::unordered_set<std::string> strFunctions = {"split", "splitAllChars"};
                if (imp.fromImport) {
                    for (const auto& item : imp.names) {
                        if (!strFunctions.count(item.name))
                            throw CompileError("unknown str function '" + item.name + "'", imp.line, imp.column);
                        project_.symbolAliases[item.alias.empty() ? item.name : item.alias] = "str." + item.name;
                    }
                } else if (!imp.alias.empty()) {
                    project_.namespaceAliases[imp.alias] = "str";
                }
                continue;
            }
            if (imp.path == "string" || imp.path == "string.regex" || imp.path == "string/regex") {
                const bool regexModule = imp.path != "string";
                project_.stringImported = true;
                if (regexModule) project_.stringRegexImported = true;
                const std::string moduleName = regexModule ? "string.regex" : "string";
                const std::unordered_set<std::string> stringFunctions = {
                    "length", "contains", "startsWith", "endsWith", "toLower", "toUpper",
                    "trim", "replace", "substring"
                };
                const std::unordered_set<std::string> regexFunctions = {"match", "search", "replace"};
                if (imp.fromImport) {
                    for (const auto& item : imp.names) {
                        const bool known = regexModule
                            ? regexFunctions.count(item.name) != 0
                            : stringFunctions.count(item.name) != 0;
                        if (!known)
                            throw CompileError("unknown " + moduleName + " function '" + item.name + "'", imp.line, imp.column);
                        project_.symbolAliases[item.alias.empty() ? item.name : item.alias] =
                            moduleName + "." + item.name;
                    }
                } else if (!imp.alias.empty()) {
                    project_.namespaceAliases[imp.alias] = moduleName;
                }
                continue;
            }
            if (imp.path == "time" || imp.path.rfind("time/", 0) == 0) {
                project_.timeImported = true;
                if (imp.path == "time") {
                    if (imp.fromImport) {
                        for (const auto& item : imp.names) {
                            if (item.name != "sleep" && item.name != "delay" && item.name != "sleepMs")
                                throw CompileError("unknown time function '" + item.name + "'", imp.line, imp.column);
                            project_.symbolAliases[item.alias.empty() ? item.name : item.alias] = "time." + item.name;
                        }
                    } else if (!imp.alias.empty()) project_.namespaceAliases[imp.alias] = "time";
                } else if (!imp.alias.empty()) {
                    const std::string function = imp.path.substr(5);
                    if (function != "sleep" && function != "delay" && function != "sleepMs")
                        throw CompileError("unknown time function '" + function + "'", imp.line, imp.column);
                    project_.symbolAliases[imp.alias] = "time." + function;
                }
                continue;
            }
            if (imp.path == "array" || imp.path.rfind("array/", 0) == 0) {
                project_.arrayImported = true;
                if (imp.path == "array") {
                    if (imp.fromImport) {
                        for (const auto& item : imp.names)
                            project_.symbolAliases[item.alias.empty() ? item.name : item.alias] = "array." + item.name;
                    } else if (!imp.alias.empty()) project_.namespaceAliases[imp.alias] = "array";
                } else if (!imp.alias.empty()) {
                    const std::string function = imp.path.substr(6);
                    project_.symbolAliases[imp.alias] = "array." + function;
                }
                continue;
            }
            if (imp.path == "container") {
                project_.containerImported = true;
                if (imp.fromImport) addFunctionImports("container");
                else if (!imp.alias.empty()) project_.namespaceAliases[imp.alias] = "container";
                continue;
            }
            if (imp.path == "net" || imp.path == "net/tls") {
                project_.netImported = true;
                if (imp.path == "net") {
                    if (imp.fromImport) {
                        for (const auto& item : imp.names)
                            project_.symbolAliases[item.alias.empty() ? item.name : item.alias] = "net." + item.name;
                    } else if (!imp.alias.empty()) project_.namespaceAliases[imp.alias] = "net";
                } else if (!imp.alias.empty()) project_.namespaceAliases[imp.alias] = "tls";
                continue;
            }
            if (imp.path == "net/http" || imp.path == "http" || imp.path == "net/websocket") {
                project_.netImported = true;
                project_.httpImported = true;
                if (!imp.alias.empty())
                    project_.namespaceAliases[imp.alias] = imp.path == "net/websocket" ? "websocket" : "http";
                if (imp.fromImport) {
                    const std::string prefix = imp.path == "net/websocket" ? "websocket" : "http";
                    for (const auto& item : imp.names)
                        project_.symbolAliases[item.alias.empty() ? item.name : item.alias] = prefix + "." + item.name;
                }
                continue;
            }

            std::string modulePath = imp.path;
            std::string selective;
            const fs::path requestedPath(modulePath);
            const std::string extension = requestedPath.extension().string();
            const bool explicitSourceFile = extension == ".fx" || extension == ".frx" || extension == ".fg";

            // Preserve the legacy "module/function" shorthand while allowing
            // explicit source paths such as import fib.fx and import "lib/fib.frx".
            if (!imp.fromImport && !explicitSourceFile) {
                const auto slash = modulePath.find('/');
                if (slash != std::string::npos) {
                    const std::string possibleModule = modulePath.substr(0, slash);
                    const fs::path moduleFx = path.parent_path() / (possibleModule + ".fx");
                    const fs::path moduleFrx = path.parent_path() / (possibleModule + ".frx");
                    if (!fs::exists(moduleFx) && !fs::exists(moduleFrx)) {
                        selective = modulePath.substr(slash + 1);
                        modulePath = possibleModule;
                    }
                }
            }

            fs::path candidate;
            if (explicitSourceFile) {
                candidate = requestedPath.is_absolute() ? requestedPath : path.parent_path() / requestedPath;
            } else {
                candidate = path.parent_path() / (modulePath + ".fx");
                if (!fs::exists(candidate)) candidate = path.parent_path() / (modulePath + ".frx");
                // Legacy .fg module resolution remains available for existing projects.
                if (!fs::exists(candidate)) candidate = path.parent_path() / (modulePath + ".fg");
                if (!fs::exists(candidate)) candidate = path.parent_path() / modulePath / "main.fx";
                if (!fs::exists(candidate)) candidate = path.parent_path() / modulePath / "main.frx";
                if (!fs::exists(candidate)) candidate = path.parent_path() / modulePath / "main.fg";
                if (!fs::exists(candidate)) {
                    const fs::path projectModuleDir = projectRoot_ / "fxm" / modulePath;
                    for (const char *file : {"main.fx", "main.frx", "main.fg"}) {
                        fs::path probe = projectModuleDir / file;
                        if (fs::exists(probe)) { candidate = probe; break; }
                    }
                }
                if (!fs::exists(candidate)) {
                    for (const auto& modulesRoot : moduleSearchPaths_) {
                        const fs::path moduleDir = modulesRoot / modulePath;
                        for (const char *file : {"main.fx", "main.frx", "main.fg"}) {
                            fs::path probe = moduleDir / file;
                            if (fs::exists(probe)) { candidate = probe; break; }
                        }
                        if (fs::exists(candidate)) break;
                        for (const char *ext : {".fx", ".frx", ".fg"}) {
                            fs::path probe = modulesRoot / (modulePath + ext);
                            if (fs::exists(probe)) { candidate = probe; break; }
                        }
                        if (fs::exists(candidate)) break;
                    }
                }
            }
            if (!fs::exists(candidate)) {
                throw CompileError("module '" + imp.path + "' was not found (expected '" + candidate.string() + "')", imp.line, imp.column);
            }

            const std::string moduleName = explicitSourceFile
                ? requestedPath.stem().string()
                : fs::path(modulePath).filename().string();
            loadFile(candidate, moduleName, false);

            if (imp.fromImport) {
                addFunctionImports(moduleName);
            } else if (!selective.empty()) {
                project_.selectiveImports[moduleName].insert(selective);
                project_.symbolAliases[imp.alias.empty() ? selective : imp.alias] = moduleName + "." + selective;
            } else {
                project_.fullImports.insert(moduleName);
                if (!imp.alias.empty()) project_.namespaceAliases[imp.alias] = moduleName;
            }
        }

        // An extern declaration in the root source can bind to an implementation
        // provided by an imported Forx source module with the same signature.
        // Unmatched extern declarations retain their native C FFI behavior.
        if (isRoot) {
            for (const auto& declaration : program->functions) {
                if (!declaration->isExtern) continue;
                std::shared_ptr<Function> implementation;
                std::string implementationKey;
                bool ambiguous = false;
                for (const auto& dependency : project_.ordered) {
                    for (const auto& candidateFunction : dependency->functions) {
                        if (candidateFunction->isExtern || candidateFunction->name != declaration->name ||
                            candidateFunction->params.size() != declaration->params.size()) continue;
                        bool sameSignature = true;
                        for (size_t i = 0; i < declaration->params.size(); ++i)
                            if (candidateFunction->params[i].type != declaration->params[i].type) sameSignature = false;
                        if (declaration->explicitReturnType && candidateFunction->explicitReturnType &&
                            candidateFunction->returnType != declaration->returnType) sameSignature = false;
                        if (!sameSignature) continue;
                        if (implementation) { ambiguous = true; break; }
                        implementation = candidateFunction;
                        implementationKey = candidateFunction->module.empty()
                            ? candidateFunction->name : candidateFunction->module + "." + candidateFunction->name;
                    }
                    if (ambiguous) break;
                }
                if (implementation && !ambiguous)
                    project_.symbolAliases[declaration->name] = implementationKey;
            }
        }

        visiting_.erase(key);
        if (!isRoot) {
            for (const auto& statement : program->statements) {
                if (statement->kind != Stmt::TypeAliasDecl)
                    throw CompileError("imported modules may contain function and type declarations only", statement->line, statement->column);
            }
        }
        project_.ordered.push_back(program);
        return program;
    }
};

struct SymbolInfo { Type type; int id = -1; };
struct MaskDefinition {
    Type outputType;
    ExprPtr expression;
    int line = 1;
    int column = 1;
};

class SemanticAnalyzer {
public:
    explicit SemanticAnalyzer(LoadedProject& project) : project_(project) {}

    void analyze() {
        // Register all aliases before resolving them, so forward references work.
        for (const auto& sourceProgram : project_.ordered) {
            for (const auto& stmt : sourceProgram->statements) {
                if (stmt->kind != Stmt::TypeAliasDecl) continue;
                if (globalTypeAliases_.count(stmt->name) || globalMasks_.count(stmt->name))
                    throw CompileError("duplicate type or mask alias '" + stmt->name + "'", stmt->line, stmt->column);
                if (stmt->maskExpr) {
                    globalMasks_[stmt->name] = {stmt->declaredType, stmt->maskExpr, stmt->line, stmt->column};
                } else {
                    globalTypeAliases_[stmt->name] = stmt->declaredType;
                }
            }
        }
        for (const auto& program : project_.ordered) {
            for (const auto& def : program->structs) {
                if (structs_.count(def.name)) throw CompileError("duplicate struct '" + def.name + "'", def.line, def.column);
                StructDef layout = def;
                for (auto& field : layout.fields) field.type = resolveAliasType(field.type, field.line, field.column);
                std::unordered_set<std::string> names;
                size_t offset = 0;
                for (auto& field : layout.fields) {
                    if (field.type.base == "Future")
                        throw CompileError("struct fields cannot contain promise handles", field.line, field.column);
                    if (!names.insert(field.name).second) throw CompileError("duplicate field '" + field.name + "'", field.line, field.column);
                    if (field.type.base == "void" && !field.type.array && field.type.pointers == 0)
                        throw CompileError("struct field cannot have type void", field.line, field.column);
                    field.offset = offset; offset += 8;
                }
                structs_[layout.name] = std::move(layout);
            }
        }
        for (const auto& sourceProgram : project_.ordered) {
            for (const auto& stmt : sourceProgram->statements) {
                if (stmt->kind != Stmt::TypeAliasDecl) continue;
                if (stmt->maskExpr) {
                    Type outputType = resolveAliasType(stmt->declaredType, stmt->line, stmt->column);
                    if (!knownTypeWithoutAliases(outputType) || outputType.base == "void" || outputType.base == "Future")
                        throw CompileError("invalid mask output type '" + outputType.str() + "'", stmt->line, stmt->column);
                    globalMasks_[stmt->name].outputType = outputType;
                    continue;
                }
                Type aliasType = resolveAliasType(stmt->declaredType, stmt->line, stmt->column);
                if (aliasType.base == stmt->name)
                    throw CompileError("type alias cannot refer to itself", stmt->line, stmt->column);
                if (aliasType.base == "Future" && aliasType.futureInner && aliasType.futureInner->base == "Future")
                    throw CompileError("nested promises are not supported, including through type aliases", stmt->line, stmt->column);
                if (!knownTypeWithoutAliases(aliasType) || aliasType.base == "void")
                    throw CompileError("invalid type alias target '" + aliasType.str() + "'", stmt->line, stmt->column);
                globalTypeAliases_[stmt->name] = aliasType;
            }
        }
        for (const auto& pair : structs_) {
            for (const auto& field : pair.second.fields) {
                if (!knownType(field.type))
                    throw CompileError("unknown type '" + field.type.str() + "' for field '" + field.name + "'", field.line, field.column);
            }
        }
        for (const auto& program : project_.ordered) {
            for (const auto& fn : program->functions) {
                std::string key = functionKey(*fn);
                if (functions_.count(key)) throw CompileError("duplicate function '" + key + "'", fn->line, fn->column);
                functions_[key] = fn;
                if (!fn->methodOwner.empty()) {
                    const std::string methodId = fn->methodOwner + "." + fn->name;
                    if (!structMethodKeys_.emplace(methodId, key).second)
                        throw CompileError("duplicate method '" + methodId + "'", fn->line, fn->column);
                }
            }
        }
        for (const auto& program : project_.ordered) {
            currentModule_ = program->module;
            for (const auto& fn : program->functions) checkFunction(fn);
        }
        currentModule_ = "";
        scopes_.clear();
        scopeSymbols_.clear();
        withFields_.clear();
        pushScope();
        mainSymbols_.clear();
        inFunction_ = false;
        loopDepth_ = 0;
        for (const auto& stmt : project_.root->statements) checkStmt(stmt);
    }

    const std::vector<int>& mainSymbols() const { return mainSymbols_; }
    size_t storageBytesForSymbol(int symbol) const {
        auto it = symbolStorageBytes_.find(symbol);
        return it == symbolStorageBytes_.end() ? 8 : it->second;
    }
    const std::unordered_map<std::string, std::shared_ptr<Function>>& functions() const { return functions_; }
    const Function* containerTargetForSymbol(int symbol) const {
        auto it = containerTargets_.find(symbol);
        if (it == containerTargets_.end()) return nullptr;
        auto fn = functions_.find(it->second);
        return fn == functions_.end() ? nullptr : fn->second.get();
    }
    size_t structSize(const std::string& name) const {
        auto it = structs_.find(name); return it == structs_.end() ? 0 : it->second.fields.size() * 8;
    }
    bool isManagedReferenceSymbol(int symbol) const {
        auto it = symbolTypes_.find(symbol);
        if (it == symbolTypes_.end()) return false;
        const Type& t = it->second;
        if (t.base == "File" || t.base == "Cont" || t.base == "ContRun" || t.base == "Future") return false;
        return t.isPointer() || t.base == "string" || t.base == "any" || structs_.count(t.base) != 0;
    }
    bool isPointerParameter(int symbol) const { return pointerParameters_.count(symbol) != 0; }
    Type symbolType(int symbol) const {
        auto it = symbolTypes_.find(symbol);
        return it == symbolTypes_.end() ? Type{"void", 0} : it->second;
    }

private:
    LoadedProject& project_;
    std::unordered_map<std::string, std::shared_ptr<Function>> functions_;
    std::unordered_map<std::string, std::string> structMethodKeys_;
    std::unordered_map<std::string, StructDef> structs_;
    std::unordered_map<std::string, Type> globalTypeAliases_;
    std::unordered_map<std::string, MaskDefinition> globalMasks_;
    std::unordered_map<int, std::string> containerTargets_;
    std::vector<std::unordered_map<std::string, SymbolInfo>> scopes_;
    std::vector<std::vector<int>> scopeSymbols_;
    // Unqualified fields exposed by active, non-aliased with blocks.
    std::vector<std::unordered_map<std::string, int>> withFields_;
    std::unordered_map<int, Type> symbolTypes_;
    std::unordered_map<int, size_t> symbolStorageBytes_;
    std::unordered_map<int, int> symbolLoopDepth_;
    std::unordered_set<int> pointerParameters_;
    std::unordered_set<int> consumedFutureSymbols_;
    std::vector<int> mainSymbols_;
    int nextSymbol_ = 0;
    std::string currentModule_;
    Function* currentFunction_ = nullptr;
    bool inFunction_ = false;
    int loopDepth_ = 0;
    std::vector<int>* activeWhenLocals_ = nullptr;
    bool inWhenCallback_ = false;

    std::string functionKey(const Function& fn) const {
        const std::string scopedName = fn.methodOwner.empty() ? fn.name : fn.methodOwner + "." + fn.name;
        return fn.module.empty() ? scopedName : fn.module + "." + scopedName;
    }
    [[noreturn]] void fail(const std::string& message, int line, int column) const {
        throw CompileError(message, line, column);
    }
    void pushScope() { scopes_.emplace_back(); scopeSymbols_.emplace_back(); }
    void popScope() { scopes_.pop_back(); scopeSymbols_.pop_back(); }
    SymbolInfo* findSymbol(const std::string& name) {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            auto found = it->find(name);
            if (found != it->end()) return &found->second;
        }
        return nullptr;
    }
    int declareSymbol(const std::string& name, const Type& type, int line, int column) {
        auto& scope = scopes_.back();
        if (scope.count(name)) fail("variable '" + name + "' is already declared in this scope", line, column);
        int id = nextSymbol_++;
        scope[name] = {type, id};
        if (activeWhenLocals_) activeWhenLocals_->push_back(id);
        else if (inFunction_) currentFunction_->symbols.push_back(id);
        else mainSymbols_.push_back(id);
        scopeSymbols_.back().push_back(id);
        symbolTypes_[id] = type;
        symbolLoopDepth_[id] = loopDepth_;
        return id;
    }
    int declareAlias(const std::string& alias, const std::string& original, int line, int column) {
        auto& scope = scopes_.back();
        if (scope.count(alias)) fail("variable '" + alias + "' is already declared in this scope", line, column);
        SymbolInfo* source = findSymbol(original);
        if (!source) fail("cannot alias unknown variable '" + original + "'", line, column);
        const SymbolInfo shared = *source;
        scope[alias] = shared;
        return shared.id;
    }
    int declareWithStorage(const Type& type, size_t bytes = 8) {
        const int id = nextSymbol_++;
        if (activeWhenLocals_) activeWhenLocals_->push_back(id);
        else if (inFunction_) currentFunction_->symbols.push_back(id);
        else mainSymbols_.push_back(id);
        scopeSymbols_.back().push_back(id);
        symbolTypes_[id] = type;
        symbolStorageBytes_[id] = bytes;
        symbolLoopDepth_[id] = loopDepth_;
        return id;
    }
    int declareWithStorageAt(const Type& type, size_t scopeIndex, size_t bytes = 8) {
        if (scopeIndex >= scopeSymbols_.size())
            throw std::runtime_error("internal compiler error: invalid when scope");
        const int id = nextSymbol_++;
        if (activeWhenLocals_) activeWhenLocals_->push_back(id);
        else if (inFunction_) currentFunction_->symbols.push_back(id);
        else mainSymbols_.push_back(id);
        scopeSymbols_[scopeIndex].push_back(id);
        symbolTypes_[id] = type;
        symbolStorageBytes_[id] = bytes;
        symbolLoopDepth_[id] = loopDepth_;
        return id;
    }
    ExprPtr cloneMaskExpression(const ExprPtr& source) const {
        if (!source) return nullptr;
        auto copy = std::make_shared<Expr>(*source);
        copy->left = cloneMaskExpression(source->left);
        copy->right = cloneMaskExpression(source->right);
        copy->args.clear();
        for (const auto& argument : source->args) copy->args.push_back(cloneMaskExpression(argument));
        copy->symbol = -1;
        copy->memberOffset = 0;
        copy->resolvedName.clear();
        copy->type = Type{};
        return copy;
    }
    void bindMaskSelf(const ExprPtr& expression, int symbol) {
        if (!expression) return;
        if (expression->kind == Expr::Name && expression->text == "self")
            expression->symbol = symbol;
        bindMaskSelf(expression->left, symbol);
        bindMaskSelf(expression->right, symbol);
        for (const auto& argument : expression->args) bindMaskSelf(argument, symbol);
    }
    bool importedStd(const std::string& name) const {
        return project_.stdFunctions.count(name) != 0;
    }
    bool isNumericCompatible(const Type& a, const Type& b) const {
        return a == b && a.isNumeric();
    }
    Type resolveAliasType(const Type& input, int line, int column) const {
        Type result = input;
        if (result.base == "Future" && result.futureInner)
            result.futureInner = std::make_shared<Type>(resolveAliasType(*result.futureInner, line, column));
        std::unordered_set<std::string> seen;
        while (globalTypeAliases_.count(result.base)) {
            if (!seen.insert(result.base).second) fail("cyclic vartype alias '" + result.base + "'", line, column);
            Type base = globalTypeAliases_.at(result.base);
            base.pointers += result.pointers;
            if (result.array) {
                base.array = true;
                base.arrayDepth = base.dimensions() + result.dimensions();
            }
            result = base;
        }
        return result;
    }
    bool knownTypeWithoutAliases(const Type& t) const {
        if (t.base == "Future") return t.pointers == 0 && !t.array && t.futureInner &&
            knownTypeWithoutAliases(*t.futureInner);
        return isKnownTypeName(t.base) || structs_.count(t.base) != 0;
    }
    bool knownType(const Type& t) const {
        return knownTypeWithoutAliases(resolveAliasType(t, 1, 1));
    }
    const StructField* findField(const std::string& name, const std::string& field) const {
        auto it = structs_.find(name); if (it == structs_.end()) return nullptr;
        for (const auto& f : it->second.fields) if (f.name == field) return &f;
        return nullptr;
    }

    void checkFunction(const std::shared_ptr<Function>& fn) {
        currentFunction_ = fn.get();
        inFunction_ = true;
        loopDepth_ = 0;
        fn->symbols.clear();
        scopes_.clear();
        scopeSymbols_.clear();
        withFields_.clear();
        pushScope();
        if (fn->params.size() > 6) fail("functions are limited to six parameters in this beta", fn->line, fn->column);
        std::unordered_set<std::string> paramNames;
        for (auto& p : fn->params) {
            if (!paramNames.insert(p.name).second) fail("duplicate parameter '" + p.name + "'", fn->line, fn->column);
            p.type = resolveAliasType(p.type, fn->line, fn->column);
            if (p.type.base == "Future")
                fail("Future values cannot be passed as function parameters in this release", fn->line, fn->column);
            if (!knownType(p.type) && p.type.base != "null") fail("unknown parameter type '" + p.type.str() + "'", fn->line, fn->column);
            p.symbol = declareSymbol(p.name, p.type, fn->line, fn->column);
            if (p.type.pointers > 0) pointerParameters_.insert(p.symbol);
        }
        if (!fn->explicitReturnType) fn->returnType = {"$unknown", 0};
        else fn->returnType = resolveAliasType(fn->returnType, fn->line, fn->column);
        if (!fn->isAsync && fn->returnType.base == "Future")
            fail("only async functions can create Future<T> return values", fn->line, fn->column);
        if (fn->isAsync) {
            if (fn->isExtern) fail("external functions cannot be async", fn->line, fn->column);
            if (!fn->explicitReturnType)
                fail("async functions require an explicit return type", fn->line, fn->column);
            if (fn->returnType.base == "Future")
                fail("async functions cannot return a promise type", fn->line, fn->column);
        }
        if (fn->isExtern) {
            auto ffiSafe = [](const Type& t) {
                return t.base != "any" && t.base != "ContRun" && t.base != "void";
            };
            size_t ffiInts = 0, ffiFloats = 0;
            for (const auto& param : fn->params) {
                if (!ffiSafe(param.type)) fail("extern C parameters support integer-like, float64, string, pointer, and struct/array handles", fn->line, fn->column);
                if (param.type.base == "float64" && !param.type.array && param.type.pointers == 0) ++ffiFloats; else ++ffiInts;
            }
            if (ffiInts > 6 || ffiFloats > 8) fail("extern C functions support at most six integer and eight float64 parameters", fn->line, fn->column);
            if (fn->returnType.base != "void" && !ffiSafe(fn->returnType))
                fail("extern C return types support integer-like, float64, string, pointer, and struct/array handles", fn->line, fn->column);
            popScope(); currentFunction_ = nullptr; inFunction_ = false; return;
        }
        for (const auto& stmt : fn->body) checkStmt(stmt);
        if (fn->returnType.base == "$unknown") fn->returnType = {"void", 0};
        if (fn->returnType.base == "void" && fn->hasValueReturn)
            fail("void function cannot return a value", fn->line, fn->column);
        popScope();
        currentFunction_ = nullptr;
        inFunction_ = false;
    }

    Type checkExpr(const ExprPtr& e) {
        if (!e) return {"void", 0};
        switch (e->kind) {
            case Expr::IntLiteral: e->type = {"int", 0}; return e->type;
            case Expr::FloatLiteral: e->type = {"float64", 0}; return e->type;
            case Expr::StringLiteral: e->type = {"string", 0}; return e->type;
            case Expr::BoolLiteral: e->type = {"bool", 0}; return e->type;
            case Expr::ErrorCode: e->type = {"error", 0}; return e->type;
            case Expr::Lambda: e->type = {"Cont", 0}; return e->type;
            case Expr::Name: {
                if (e->text == "null") { e->type = {"null", 0}; return e->type; }
                // Synthetic names are used for the cached receiver of a with block.
                if (e->symbol >= 0) {
                    e->type = symbolType(e->symbol);
                    return e->type;
                }
                SymbolInfo* sym = findSymbol(e->text);
                if (!sym) {
                    for (auto context = withFields_.rbegin(); context != withFields_.rend(); ++context) {
                        auto field = context->find(e->text);
                        if (field == context->end()) continue;
                        auto owner = std::make_shared<Expr>();
                        owner->kind = Expr::Name;
                        owner->text = "<with>";
                        owner->symbol = field->second;
                        owner->line = e->line;
                        owner->column = e->column;
                        e->kind = Expr::Member;
                        e->left = owner;
                        return checkExpr(e);
                    }
                    std::string functionName = e->text;
                    auto functionAlias = project_.symbolAliases.find(functionName);
                    if (functionAlias != project_.symbolAliases.end()) functionName = functionAlias->second;
                    else {
                        const auto dot = functionName.find('.');
                        if (dot != std::string::npos) {
                            const auto namespaceAlias = project_.namespaceAliases.find(functionName.substr(0, dot));
                            if (namespaceAlias != project_.namespaceAliases.end())
                                functionName = namespaceAlias->second + functionName.substr(dot);
                        }
                    }
                    const std::string local = functionName.find('.') != std::string::npos
                        ? functionName
                        : (currentModule_.empty() ? functionName : currentModule_ + "." + functionName);
                    auto fn = functions_.find(local);
                    if (fn == functions_.end()) fn = functions_.find(functionName);
                    if (fn != functions_.end()) {
                        e->resolvedName = fn->first;
                        e->type = {"Cont", 0};
                        return e->type;
                    }
                    fail("unknown variable '" + e->text + "'", e->line, e->column);
                }
                if (sym->type.base == "Future" && consumedFutureSymbols_.count(sym->id))
                    fail("Promise has already been consumed by await or when", e->line, e->column);
                e->symbol = sym->id;
                e->type = sym->type;
                return e->type;
            }
            case Expr::Await: {
                Type future = checkExpr(e->left);
                if (future.base != "Future" || !future.futureInner)
                    fail("await expects a Future<T> value", e->line, e->column);
                if (e->left && e->left->kind == Expr::Name && e->left->symbol >= 0) {
                    const int symbol = e->left->symbol;
                    auto createdDepth = symbolLoopDepth_.find(symbol);
                    if (createdDepth != symbolLoopDepth_.end() && loopDepth_ > createdDepth->second)
                        fail("a Promise created outside this loop cannot be awaited repeatedly inside it", e->line, e->column);
                    if (!consumedFutureSymbols_.insert(symbol).second)
                        fail("Promise has already been consumed by await or when", e->line, e->column);
                }
                e->type = *future.futureInner;
                return e->type;
            }
            case Expr::Unary: {
                Type value = checkExpr(e->left);
                if (value.base == "Future")
                    fail("Future handles cannot be referenced or dereferenced; await the original variable", e->line, e->column);
                if (e->text == "-") {
                    if (!value.isNumeric()) fail("unary '-' requires a numeric value", e->line, e->column);
                    e->type = value;
                } else if (e->text == "+") {
                    if (!value.isNumeric()) fail("unary '+' requires a numeric value", e->line, e->column);
                    e->type = value;
                } else if (e->text == "!") {
                    if (value.base != "bool" || value.pointers != 0) fail("'!' requires a bool value", e->line, e->column);
                    e->type = {"bool", 0};
                } else if (e->text == "&") {
                    if (e->left->kind == Expr::Name && e->left->symbol >= 0 && isPointerParameter(e->left->symbol) && value.pointers == 1) {
                        // Reference-parameter shorthand: &parameter means the value behind its pointer.
                        e->dereferenceSyntax = true;
                        e->type = value;
                        --e->type.pointers;
                    } else {
                        if (e->left->kind != Expr::Name && e->left->kind != Expr::Index &&
                            e->left->kind != Expr::Member && !(e->left->kind == Expr::Unary && (e->left->text == "*" || e->left->dereferenceSyntax)))
                            fail("address-of requires an assignable variable, array element, struct field, or dereference", e->line, e->column);
                        e->type = value;
                        ++e->type.pointers;
                    }
                } else if (e->text == "*") {
                    if (!value.isPointer()) fail("cannot dereference non-pointer type '" + value.str() + "'", e->line, e->column);
                    e->type = value;
                    --e->type.pointers;
                }
                return e->type;
            }
            case Expr::Binary: {
                Type left = checkExpr(e->left);
                Type right = checkExpr(e->right);
                if (left.base == "Future" || right.base == "Future")
                    fail("Future values can only be consumed with await", e->line, e->column);
                const std::string& op = e->text;
                if (op == "+" && left.base == "string" && right.base == "string" &&
                    left.pointers == 0 && right.pointers == 0 && !left.array && !right.array) {
                    e->type = {"string", 0};
                } else if (op == "&&" || op == "||") {
                    if (left.base != "bool" || right.base != "bool" || left.pointers || right.pointers)
                        fail("logical operators require bool operands", e->line, e->column);
                    e->type = {"bool", 0};
                } else if (op == "==" || op == "!=") {
                    if (left != right && !(left.base == "null" && right.isNullable()) && !(right.base == "null" && left.isNullable()))
                        fail("cannot compare '" + left.str() + "' with '" + right.str() + "'", e->line, e->column);
                    e->type = {"bool", 0};
                } else if (op == "<" || op == "<=" || op == ">" || op == ">=") {
                    if (left != right || !(left.isNumeric() || (left.base == "string" && left.pointers == 0)))
                        fail("comparison requires matching numeric or string types", e->line, e->column);
                    e->type = {"bool", 0};
                } else {
                    if (!isNumericCompatible(left, right)) fail("operator '" + op + "' requires matching numeric operands", e->line, e->column);
                    if (op == "%" && left.base != "int") fail("'%' is only available for int values", e->line, e->column);
                    // Division by zero is a runtime error (E045), so it can be caught by try/catch.
                    e->type = left;
                }
                return e->type;
            }
            case Expr::Index: {
                Type arrayType = checkExpr(e->left);
                Type indexType = checkExpr(e->right);
                if (!arrayType.array || arrayType.pointers != 0)
                    fail("indexing requires a typed dynamic array", e->line, e->column);
                if (indexType.base != "int" || indexType.pointers || indexType.array)
                    fail("array index must be int", e->line, e->column);
                e->type = arrayType;
                e->type.arrayDepth = std::max(0, arrayType.dimensions() - 1);
                e->type.array = e->type.arrayDepth > 0;
                return e->type;
            }
            case Expr::Member: {
                Type owner = checkExpr(e->left);
                if (owner.array || owner.pointers || !structs_.count(owner.base))
                    fail("field access requires a struct value", e->line, e->column);
                const StructField* field = findField(owner.base, e->text);
                if (!field) fail("struct '" + owner.base + "' has no field '" + e->text + "'", e->line, e->column);
                e->memberOffset = field->offset; e->type = field->type; return e->type;
            }
            case Expr::Call: return checkCall(e);
        }
        return {"void", 0};
    }

    Type checkCall(const ExprPtr& e) {
        if (!e->left || e->left->kind != Expr::Name)
            fail("only named functions can be called in this beta", e->line, e->column);
        std::string name = e->left->text;
        auto alias = project_.symbolAliases.find(name);
        if (alias != project_.symbolAliases.end()) {
            name = alias->second;
        } else {
            const auto dot = name.find('.');
            if (dot != std::string::npos) {
                const auto namespaceAlias = project_.namespaceAliases.find(name.substr(0, dot));
                if (namespaceAlias != project_.namespaceAliases.end())
                    name = namespaceAlias->second + name.substr(dot);
            }
        }
        if (name == "open" && project_.fsImported) name = "fs.open";
        if (name.rfind("time.", 0) == 0) {
            if (!project_.timeImported)
                fail("time module is not imported; add import time;", e->line, e->column);
            const std::string method = name.substr(5);
            if (method != "sleep" && method != "delay" && method != "sleepMs")
                fail("unknown time function '" + method + "'", e->line, e->column);
            name = "sleepMs"; // time durations are expressed in milliseconds.
        }
        std::vector<Type> argTypes;
        for (const auto& arg : e->args) argTypes.push_back(checkExpr(arg));
        for (const Type& argumentType : argTypes)
            if (argumentType.base == "Future")
                fail("Future values cannot be passed as function arguments; await them first", e->line, e->column);

        if (name.rfind("str.", 0) == 0) {
            if (!project_.strImported)
                fail("str module is not imported; add import str;", e->line, e->column);
            const std::string method = name.substr(4);
            e->resolvedName = name;
            requireArgCount(e, 1, 1, method);
            if (argTypes[0] != Type{"string", 0})
                fail("str." + method + " expects one string", e->line, e->column);
            if (method != "split" && method != "splitAllChars")
                fail("unknown str function '" + method + "'", e->line, e->column);
            e->type = {"string", 0, true};
            return e->type;
        }
        if (name.rfind("string.", 0) == 0) {
            if (!project_.stringImported)
                fail("string module is not imported; add import string;", e->line, e->column);
            e->resolvedName = name;
            const std::string prefix = "string.regex.";
            if (name.rfind(prefix, 0) == 0) {
                if (!project_.stringRegexImported)
                    fail("string.regex module is not imported; add import string.regex;", e->line, e->column);
                const std::string method = name.substr(prefix.size());
                if (method == "match" || method == "search") {
                    requireArgCount(e, 2, 2, method);
                    if (argTypes[0] != Type{"string", 0} || argTypes[1] != Type{"string", 0})
                        fail("string.regex." + method + " expects (string value, string pattern)", e->line, e->column);
                    e->type = {"bool", 0};
                } else if (method == "replace") {
                    requireArgCount(e, 3, 3, method);
                    for (const Type& type : argTypes)
                        if (type != Type{"string", 0})
                            fail("string.regex.replace expects (string value, string pattern, string replacement)", e->line, e->column);
                    e->type = {"string", 0};
                } else {
                    fail("unknown string.regex function '" + method + "'", e->line, e->column);
                }
                return e->type;
            }
            const std::string method = name.substr(7);
            if (method == "length") {
                requireArgCount(e, 1, 1, method);
                if (argTypes[0] != Type{"string", 0}) fail("string.length expects a string", e->line, e->column);
                e->type = {"int", 0};
            } else if (method == "contains" || method == "startsWith" || method == "endsWith") {
                requireArgCount(e, 2, 2, method);
                if (argTypes[0] != Type{"string", 0} || argTypes[1] != Type{"string", 0})
                    fail("string." + method + " expects two strings", e->line, e->column);
                e->type = {"bool", 0};
            } else if (method == "toLower" || method == "toUpper" || method == "trim") {
                requireArgCount(e, 1, 1, method);
                if (argTypes[0] != Type{"string", 0}) fail("string." + method + " expects a string", e->line, e->column);
                e->type = {"string", 0};
            } else if (method == "replace") {
                requireArgCount(e, 3, 3, method);
                for (const Type& type : argTypes)
                    if (type != Type{"string", 0})
                        fail("string.replace expects (string value, string old, string replacement)", e->line, e->column);
                e->type = {"string", 0};
            } else if (method == "substring") {
                requireArgCount(e, 3, 3, method);
                if (argTypes[0] != Type{"string", 0} || argTypes[1] != Type{"int", 0} || argTypes[2] != Type{"int", 0})
                    fail("string.substring expects (string value, int start, int length)", e->line, e->column);
                e->type = {"string", 0};
            } else {
                fail("unknown string function '" + method + "'", e->line, e->column);
            }
            return e->type;
        }

        if (name.rfind("gc.", 0) == 0)
            fail("unknown function '" + name + "'", e->line, e->column);
        if (name.rfind("memory.", 0) == 0)
            fail("unknown function '" + name + "': the memory namespace was removed in Forx 0.1.00; memory is collected automatically and trash releases references", e->line, e->column);

        // Container methods are receiver calls lowered to the native worker-pool runtime.
        const auto receiverDot = name.rfind('.');
        if (receiverDot != std::string::npos) {
            const std::string receiverName = name.substr(0, receiverDot);
            const std::string method = name.substr(receiverDot + 1);
            SymbolInfo* receiver = findSymbol(receiverName);
            if (receiver && (receiver->type.base == "Cont" || receiver->type.base == "ContRun")) {
                if (!project_.containerImported) fail("container module is not imported; add import \"container\";", e->line, e->column);
                project_.containerUsed = true;
                e->symbol = receiver->id;
                e->resolvedName = "container." + method;
                if (receiver->type.base == "Cont" && method == "run") {
                    if (e->args.size() > 6) fail("container.run supports at most six arguments", e->line, e->column);
                    auto targetName = containerTargets_.find(receiver->id);
                    if (targetName != containerTargets_.end()) {
                        const auto fn = functions_.find(targetName->second);
                        if (fn != functions_.end()) {
                            if (fn->second->params.size() != argTypes.size()) fail("container.run argument count does not match its function", e->line, e->column);
                            for (size_t i = 0; i < argTypes.size(); ++i) {
                                const Type expected = fn->second->params[i].type;
                                if (argTypes[i] != expected && expected.base != "any" && !(argTypes[i].base == "null" && expected.isNullable()))
                                    fail("container.run argument type does not match its function", e->line, e->column);
                            }
                        }
                    }
                    e->type = {"ContRun", 0};
                } else if (receiver->type.base == "ContRun" && method == "finish") {
                    requireArgCount(e, 1, 1, method);
                    if (argTypes[0].base != "Cont" || e->args[0]->resolvedName.empty())
                        fail("container.finish expects a named zero-argument callback function", e->line, e->column);
                    auto callback = functions_.find(e->args[0]->resolvedName);
                    if (callback == functions_.end() || !callback->second->params.empty() ||
                        callback->second->returnType.base != "void")
                        fail("container.finish callback must take no arguments and return void", e->line, e->column);
                    e->type = {"int", 0};
                } else if (receiver->type.base == "ContRun" && method == "wait") {
                    requireArgCount(e, 0, 0, method); e->type = {"int", 0};
                } else if (receiver->type.base == "ContRun" && method == "isRunning") {
                    requireArgCount(e, 0, 0, method); e->type = {"bool", 0};
                } else if (receiver->type.base == "ContRun" && method == "isFinished") {
                    requireArgCount(e, 0, 0, method); e->type = {"bool", 0};
                } else if (receiver->type.base == "ContRun" && method == "result") {
                    requireArgCount(e, 0, 0, method); e->type = {"int", 0};
                } else if (receiver->type.base == "ContRun" && method == "cancel") {
                    requireArgCount(e, 0, 0, method); e->type = {"bool", 0};
                } else if (receiver->type.base == "ContRun" && method == "release") {
                    requireArgCount(e, 0, 0, method); e->type = {"void", 0};
                } else {
                    fail("unknown container method '" + method + "'", e->line, e->column);
                }
                return e->type;
            }
        }

        // File methods are written as file.read(...), file.write(...), and file.close().
        const auto memberDot = name.rfind('.');
        if (memberDot != std::string::npos && name.rfind("fs.", 0) != 0 &&
            name.rfind("std.", 0) != 0 && name.rfind("array.", 0) != 0 &&
            name.rfind("net.", 0) != 0 && name.rfind("http.", 0) != 0 && name.rfind("tls.", 0) != 0 && name.rfind("websocket.", 0) != 0) {
            const std::string receiverName = name.substr(0, memberDot);
            SymbolInfo* receiver = findSymbol(receiverName);
            if (receiver && receiver->type.base == "File" && receiver->type.pointers == 0 && !receiver->type.array) {
                if (!project_.fsImported) fail("File methods require import \"fs\"", e->line, e->column);
                const std::string method = name.substr(memberDot + 1);
                e->symbol = receiver->id;
                e->resolvedName = "fs.File." + method;
                if (method == "read") {
                    requireArgCount(e, 0, 2, method);
                    for (const Type& t : argTypes) if (t.base != "int" || t.pointers || t.array)
                        fail("File.read line arguments must be int", e->line, e->column);
                    e->type = {"string", 0};
                } else if (method == "write") {
                    requireArgCount(e, 1, 1, method);
                    if (argTypes[0] != Type{"string", 0}) fail("File.write expects a string", e->line, e->column);
                    e->type = {"int", 0};
                } else if (method == "close") {
                    requireArgCount(e, 0, 0, method);
                    e->type = {"int", 0};
                } else if (method == "isOpen") {
                    requireArgCount(e, 0, 0, method);
                    e->type = {"bool", 0};
                } else fail("unknown File method '" + method + "'", e->line, e->column);
                return e->type;
            }
        }

        if (name.rfind("fs.", 0) == 0) {
            if (!project_.fsImported) fail("filesystem module is not imported; add import \"fs\";", e->line, e->column);
            const std::string method = name.substr(3);
            e->resolvedName = name;
            if (method == "open") {
                requireArgCount(e, 2, 2, method);
                if (argTypes[0] != Type{"string", 0} || argTypes[1] != Type{"string", 0}) fail("fs.open expects (string mode, string path)", e->line, e->column);
                e->type = {"File", 0};
            } else fail("unknown filesystem function '" + method + "'", e->line, e->column);
            return e->type;
        }

        if (name == "sleep" || name == "sleepMs") {
            requireArgCount(e, 1, 1, name);
            if (argTypes[0] != Type{"int", 0}) fail(name + " expects an integer duration", e->line, e->column);
            e->resolvedName = name;
            e->type = {"void", 0};
            return e->type;
        }

        if (name.rfind("std.", 0) == 0) {
            const std::string method = name.substr(4);
            if (!importedStd(method)) fail("std." + method + " is not imported; add import \"std\" or import \"std/" + method + "\";", e->line, e->column);
            e->resolvedName = name;
            if (method == "print" || method == "println" || method == "printf" || method == "log") {
                requireArgCount(e, 1, 1, method);
                if (argTypes[0].base == "void" || argTypes[0].base == "$unknown") fail("cannot print a value with unresolved type", e->line, e->column);
                e->type = {"void", 0};
            } else if (method == "breakline") {
                requireArgCount(e, 0, 0, method); e->type = {"void", 0};
            } else if (method == "cursor" || method == "cursormax") {
                requireArgCount(e, 0, 0, method); e->type = {"int", 0};
            } else if (method == "setcursor") {
                requireArgCount(e, 2, 2, method);
                if (argTypes[0].base != "int" || argTypes[1].base != "int") fail("setcursor expects two int arguments", e->line, e->column);
                e->type = {"void", 0};
            } else if (method == "scanint") {
                requireArgCount(e, 0, 1, method); e->type = {"int", 0};
            } else if (method == "scanfloat") {
                requireArgCount(e, 0, 1, method); e->type = {"float64", 0};
            } else if (method == "scanstr" || method == "scanstring") {
                requireArgCount(e, 0, 1, method); e->type = {"string", 0};
            } else {
                fail("std." + method + " is reserved but not implemented in this beta", e->line, e->column);
            }
            return e->type;
        }
        if (name.rfind("array.", 0) == 0) {
            const std::string method = name.substr(6);
            e->resolvedName = name;
            if (method == "newInt" || method == "newFloat64" || method == "newBool" || method == "newString" || method == "newAny") {
                requireArgCount(e, 1, 1, method);
                if (argTypes[0].base != "int" || argTypes[0].pointers || argTypes[0].array) fail("array allocation length must be int", e->line, e->column);
                const std::string base = method == "newInt" ? "int" : method == "newFloat64" ? "float64" : method == "newBool" ? "bool" : method == "newString" ? "string" : "any";
                e->type = {base, 0, true};
            } else if (method.size() > 3 && method.rfind("new", 0) == 0) {
                std::string suffix = method.substr(3);
                bool twoD = suffix.size() > 2 && suffix.substr(suffix.size() - 2) == "2D";
                if (twoD) suffix.resize(suffix.size() - 2);
                std::string base = suffix;
                if (base == "Int") base = "int";
                else if (base == "Float64") base = "float64";
                else if (base == "Bool") base = "bool";
                else if (base == "String") base = "string";
                else if (base == "Any") base = "any";
                Type elem{base, 0};
                if (!knownType(elem) || base == "void" || base == "File" || base == "ContRun")
                    fail("unknown array element type '" + base + "'", e->line, e->column);
                requireArgCount(e, twoD ? 2 : 1, twoD ? 2 : 1, method);
                for (const Type& t : argTypes) if (t.base != "int" || t.pointers || t.array) fail("array dimensions must be int", e->line, e->column);
                e->type = {base, 0, true, twoD ? 2 : 1};
            } else if (method.rfind("new", 0) == 0 && method.size() > 2) {
                fail("unsupported array constructor", e->line, e->column);
            } else if (method == "len") {
                requireArgCount(e, 1, 1, method);
                if (!argTypes[0].array) fail("array.len expects a dynamic array", e->line, e->column);
                e->type = {"int", 0};
            } else if (method == "append") {
                requireArgCount(e, 2, 2, method);
                if (!argTypes[0].array || argTypes[0].dimensions() != 1 ||
                    (argTypes[0].base != argTypes[1].base && argTypes[0].base != "any") || argTypes[1].array || argTypes[1].pointers)
                    fail("array.append expects a one-dimensional array and a value of its element type", e->line, e->column);
                e->type = argTypes[0];
            } else {
                fail("array." + method + " is not implemented; supported: typed new, new<Type>2D, len, append", e->line, e->column);
            }
            return e->type;
        }
        if (name.rfind("net.", 0) == 0) {
            if (!project_.netImported) fail("net module is not imported; add import \"net\";", e->line, e->column);
            const std::string m=name.substr(4); e->resolvedName=name;
            auto I=[&](size_t n){return n<argTypes.size()&&argTypes[n]==Type{"int",0};};
            auto S=[&](size_t n){return n<argTypes.size()&&argTypes[n]==Type{"string",0};};
            auto P=[&](size_t n){return n<argTypes.size()&&argTypes[n].isPointer();};
            if(m=="tcpSocket"||m=="udpSocket"||m=="tcpSocket6"||m=="udpSocket6"){requireArgCount(e,0,0,m);e->type={"int",0};}
            else if(m=="isIPv4"){requireArgCount(e,1,1,m);if(!S(0))fail("net.isIPv4 expects string",e->line,e->column);e->type={"bool",0};}
            else if(m=="connectHost"||m=="udpConnectHost"){requireArgCount(e,3,3,m);if(!S(0)||!I(1)||!I(2))fail("connectHost expects (string host, int port, int family 4|6)",e->line,e->column);e->type={"int",0};}
            else if(m=="bindHost"){requireArgCount(e,4,4,m);if(!I(0)||!S(1)||!I(2)||!I(3))fail("bindHost expects (int fd, string host, int port, int family)",e->line,e->column);e->type={"int",0};}
            else if(m=="sendTo"){requireArgCount(e,6,6,m);if(!I(0)||!S(1)||!I(2)||!P(3)||!I(4)||!I(5))fail("sendTo expects (fd, host, port, buffer, length, family)",e->line,e->column);e->type={"int",0};}
            else if(m=="recvFrom"){requireArgCount(e,3,3,m);if(!I(0)||!P(1)||!I(2))fail("recvFrom expects (fd, buffer, length)",e->line,e->column);e->type={"int",0};}
            else if(m=="sendAll"){requireArgCount(e,3,3,m);if(!I(0)||!P(1)||!I(2))fail("sendAll expects (fd, buffer, length)",e->line,e->column);e->type={"int",0};}
            else if(m=="shutdown"||m=="close"){requireArgCount(e,1,1,m);if(!I(0))fail(m+" expects socket descriptor",e->line,e->column);e->type={"int",0};}
            else if(m=="setTimeout"){requireArgCount(e,2,2,m);if(!I(0)||!I(1))fail("setTimeout expects (fd, milliseconds)",e->line,e->column);e->type={"int",0};}
            else if(m=="bind"){requireArgCount(e,3,3,m);if(!I(0)||!S(1)||!I(2))fail("bind expects (fd, IPv4, port)",e->line,e->column);e->type={"int",0};}
            else if(m=="listen"){requireArgCount(e,2,2,m);if(!I(0)||!I(1))fail("listen expects (fd, backlog)",e->line,e->column);e->type={"int",0};}
            else if(m=="accept"){requireArgCount(e,1,1,m);if(!I(0))fail("accept expects fd",e->line,e->column);e->type={"int",0};}
            else if(m=="connect"||m=="udpConnect"){requireArgCount(e,2,2,m);if(!S(0)||!I(1))fail(m+" expects (IPv4, port)",e->line,e->column);e->type={"int",0};}
            else if(m=="recv"||m=="send"){requireArgCount(e,3,3,m);if(!I(0)||!P(1)||!I(2))fail(m+" expects (fd, buffer, length)",e->line,e->column);e->type={"int",0};}
            else { fail("unknown net operation '"+m+"'",e->line,e->column); }
            return e->type;
        }
        if (name.rfind("tls.",0)==0) {
            if(!project_.netImported) { fail("TLS requires import \"net/tls\"",e->line,e->column); }
            const std::string m=name.substr(4);e->resolvedName=name;
            if(m=="client"){requireArgCount(e,2,2,m);if(argTypes[0]!=Type{"int",0}||argTypes[1]!=Type{"string",0})fail("tls.client expects (fd, hostname)",e->line,e->column);e->type={"int",0};}
            else if(m=="server"){requireArgCount(e,3,3,m);if(argTypes[0]!=Type{"int",0}||argTypes[1]!=Type{"string",0}||argTypes[2]!=Type{"string",0})fail("tls.server expects (fd, certificate, private key)",e->line,e->column);e->type={"int",0};}
            else if(m=="read"||m=="write"){requireArgCount(e,3,3,m);if(argTypes[0]!=Type{"int",0}||!argTypes[1].isPointer()||argTypes[2]!=Type{"int",0})fail("TLS read/write expects (handle, buffer, length)",e->line,e->column);e->type={"int",0};}
            else if(m=="close"){requireArgCount(e,1,1,m);if(argTypes[0]!=Type{"int",0})fail("tls.close expects handle",e->line,e->column);e->type={"int",0};}else { fail("unknown TLS operation",e->line,e->column); }
            return e->type;
        }
        if (name.rfind("websocket.",0)==0) {
            if(!project_.httpImported) { fail("WebSocket requires import \"net/websocket\"",e->line,e->column); }
            const std::string m=name.substr(10);e->resolvedName=name;
            if(m=="accept"){requireArgCount(e,2,2,m);if(argTypes[0]!=Type{"int",0}||argTypes[1]!=Type{"string",0})fail("websocket.accept expects (fd, key)",e->line,e->column);e->type={"int",0};}
            else if(m=="connect"){requireArgCount(e,3,3,m);if(argTypes[0]!=Type{"int",0}||argTypes[1]!=Type{"string",0}||argTypes[2]!=Type{"string",0})fail("websocket.connect expects (fd, host, path)",e->line,e->column);e->type={"int",0};}
            else if(m=="read"||m=="write"||m=="writeClient"){requireArgCount(e,3,3,m);if(argTypes[0]!=Type{"int",0}||!argTypes[1].isPointer()||argTypes[2]!=Type{"int",0})fail("WebSocket read/write expects (fd, buffer, capacity)",e->line,e->column);e->type={"int",0};}else { fail("unknown WebSocket operation",e->line,e->column); }
            return e->type;
        }
        if (name.rfind("http.", 0) == 0) {
            if (!project_.httpImported) fail("HTTP module is not imported; add import \"net/http\";", e->line, e->column);
            const std::string m=name.substr(5);e->resolvedName=name;
            auto I=[&](size_t n){return n<argTypes.size()&&argTypes[n]==Type{"int",0};};auto S=[&](size_t n){return n<argTypes.size()&&argTypes[n]==Type{"string",0};};auto P=[&](size_t n){return n<argTypes.size()&&argTypes[n].isPointer();};
            if(m=="read"){requireArgCount(e,3,3,m);if(!I(0)||!P(1)||!I(2))fail("http.read expects (fd, buffer, capacity)",e->line,e->column);e->type={"int",0};}
            else if(m=="respond"){requireArgCount(e,3,3,m);if(!I(0)||!I(1)||!S(2))fail("http.respond expects (fd, status, body)",e->line,e->column);e->type={"int",0};}
            else if(m=="parse"){requireArgCount(e,2,2,m);if(!P(0)||!I(1))fail("http.parse expects (buffer, length)",e->line,e->column);e->type={"int",0};}
            else if(m=="method"||m=="path"||m=="body"){requireArgCount(e,1,1,m);if(!I(0))fail("HTTP request accessor expects request handle",e->line,e->column);e->type={"string",0};}
            else if(m=="header"){requireArgCount(e,2,2,m);if(!I(0)||!S(1))fail("http.header expects (request, name)",e->line,e->column);e->type={"string",0};}
            else if(m=="requestFree"){requireArgCount(e,1,1,m);if(!I(0))fail("http.requestFree expects request handle",e->line,e->column);e->type={"int",0};}
            else if(m=="request"){requireArgCount(e,6,6,m);if(!I(0)||!S(1)||!S(2)||!S(3)||!P(4)||!I(5))fail("http.request expects (fd, method, path, host, buffer, capacity)",e->line,e->column);e->type={"int",0};}
            else if(m=="routeAdd"){requireArgCount(e,4,4,m);if(!S(0)||!S(1)||!I(2)||!S(3))fail("http.routeAdd expects (method, path, status, body)",e->line,e->column);e->type={"int",0};}
            else if(m=="dispatch"){requireArgCount(e,3,3,m);if(!I(0)||!S(1)||!S(2))fail("http.dispatch expects (fd, method, path)",e->line,e->column);e->type={"int",0};}
            else if(m=="useHeader"){requireArgCount(e,2,2,m);if(!S(0)||!S(1))fail("http.useHeader expects (name, value)",e->line,e->column);e->type={"int",0};}
            else { fail("unknown HTTP operation '"+m+"'",e->line,e->column); }
            return e->type;
        }

        bool structMethodCall = false;
        std::string structMethodName;
        const size_t methodDot = name.rfind('.');
        if (methodDot != std::string::npos) {
            const std::string receiverPath = name.substr(0, methodDot);
            const std::string methodName = name.substr(methodDot + 1);
            const size_t rootDot = receiverPath.find('.');
            const std::string rootName = receiverPath.substr(0, rootDot);
            bool rootIsValue = findSymbol(rootName) != nullptr;
            if (!rootIsValue) {
                for (const auto& context : withFields_)
                    if (context.count(rootName)) { rootIsValue = true; break; }
            }
            if (rootIsValue) {
                std::stringstream receiverParts(receiverPath);
                std::string part;
                ExprPtr receiverExpr;
                bool first = true;
                while (std::getline(receiverParts, part, '.')) {
                    if (first) {
                        receiverExpr = std::make_shared<Expr>();
                        receiverExpr->kind = Expr::Name;
                        receiverExpr->text = part;
                        receiverExpr->line = e->line;
                        receiverExpr->column = e->column;
                        first = false;
                    } else {
                        auto member = std::make_shared<Expr>();
                        member->kind = Expr::Member;
                        member->text = part;
                        member->left = receiverExpr;
                        member->line = e->line;
                        member->column = e->column;
                        receiverExpr = member;
                    }
                }
                Type receiverType = checkExpr(receiverExpr);
                if (receiverType.pointers == 0 && !receiverType.array &&
                    structs_.count(receiverType.base) != 0) {
                    const std::string methodId = receiverType.base + "." + methodName;
                    auto method = structMethodKeys_.find(methodId);
                    if (method != structMethodKeys_.end()) {
                        e->args.insert(e->args.begin(), receiverExpr);
                        argTypes.insert(argTypes.begin(), receiverType);
                        name = method->second;
                        structMethodCall = true;
                        structMethodName = methodName;
                    }
                }
            }
        }

        std::string resolved;
        if (name.find('.') != std::string::npos) {
            resolved = name;
        } else {
            const std::string local = currentModule_.empty() ? name : currentModule_ + "." + name;
            if (functions_.count(local)) resolved = local;
            else resolved = name;
        }
        auto found = functions_.find(resolved);
        if (found == functions_.end()) fail("unknown function '" + name + "'", e->line, e->column);
        if (resolved.find('.') != std::string::npos) {
            auto dot = resolved.find('.');
            std::string mod = resolved.substr(0, dot);
            auto selection = project_.selectiveImports.find(mod);
            const std::string importedName = structMethodCall ? structMethodName : resolved.substr(dot + 1);
            if (!project_.fullImports.count(mod) && selection != project_.selectiveImports.end() && !selection->second.empty() && !selection->second.count(importedName))
                fail("function '" + resolved + "' was not imported; import '" + mod + "/" + importedName + "' or the whole module", e->line, e->column);
        }
        const auto& fn = *found->second;
        for (const Type& argType : argTypes)
            if (argType.base == "Future")
                fail("Future values cannot be passed as function arguments; await them first", e->line, e->column);
        if (argTypes.size() != fn.params.size())
            fail("function '" + name + "' expects " + std::to_string(fn.params.size()) + " argument(s), got " + std::to_string(argTypes.size()), e->line, e->column);
        if (argTypes.size() > 6) fail("function calls are limited to six arguments in this beta", e->line, e->column);
        for (size_t i = 0; i < argTypes.size(); ++i) {
            const Type expected = fn.params[i].type;
            if (argTypes[i] != expected && fn.params[i].type.base != "any" &&
                !(argTypes[i].base == "null" && expected.isNullable())) {
                const bool implicitRef = expected.pointers == 1 && argTypes[i].pointers == 0 &&
                    expected.base == argTypes[i].base && expected.array == argTypes[i].array &&
                    expected.dimensions() == argTypes[i].dimensions() &&
                    (e->args[i]->kind == Expr::Name || e->args[i]->kind == Expr::Index || e->args[i]->kind == Expr::Member);
                if (!implicitRef)
                    fail("argument " + std::to_string(i + 1) + " of '" + name + "' expects " + expected.str() + ", got " + argTypes[i].str(), e->line, e->column);
                e->args[i]->implicitAddress = true;
            }
        }
        if (fn.returnType.base == "$unknown") fail("return type of '" + name + "' is not known yet; add an explicit return type or move its definition earlier", e->line, e->column);
        const Type callReturnType = resolveAliasType(fn.returnType, e->line, e->column);
        e->resolvedName = resolved;
        if (fn.isAsync) {
            project_.containerUsed = true;
            e->type = Type{"Future", 0};
            e->type.futureInner = std::make_shared<Type>(callReturnType);
        } else {
            e->type = callReturnType;
        }
        return e->type;
    }

    void requireArgCount(const ExprPtr& e, size_t min, size_t max, const std::string& name) const {
        if (e->args.size() < min || e->args.size() > max)
            fail(name + " expects " + (min == max ? std::to_string(min) : std::to_string(min) + " to " + std::to_string(max)) + " argument(s)", e->line, e->column);
    }

    void collectExprSymbols(const ExprPtr& expr, std::unordered_set<int>& output) const {
        if (!expr) return;
        if (expr->symbol >= 0) output.insert(expr->symbol);
        collectExprSymbols(expr->left, output);
        collectExprSymbols(expr->right, output);
        for (const auto& arg : expr->args) collectExprSymbols(arg, output);
    }

    void collectStmtSymbols(const StmtPtr& stmt, std::unordered_set<int>& output) const {
        if (!stmt) return;
        collectExprSymbols(stmt->expr, output);
        collectExprSymbols(stmt->expr2, output);
        collectExprSymbols(stmt->maskExpr, output);
        if (stmt->init) collectStmtSymbols(stmt->init, output);
        if (stmt->step) collectStmtSymbols(stmt->step, output);
        for (const auto& child : stmt->body) collectStmtSymbols(child, output);
        for (const auto& child : stmt->elseBody) collectStmtSymbols(child, output);
        for (const auto& arm : stmt->compareArms)
            for (const auto& child : arm.body) collectStmtSymbols(child, output);
    }

    void checkStmt(const StmtPtr& s) {
        switch (s->kind) {
            case Stmt::Block:
                pushScope();
                for (const auto& child : s->body) checkStmt(child);
                s->scopeSymbols = scopeSymbols_.back();
                popScope();
                break;
            case Stmt::VarDecl: {
                Type t;
                if (s->expr) {
                    Type init = checkExpr(s->expr);
                    if (init.base == "Future" && s->expr->kind == Expr::Name)
                        fail("Future values cannot be copied; initialize a new Future from an async call", s->line, s->column);
                    if (init.base == "Future" && s->hasDeclaredType && s->declaredType.base == "any")
                        fail("Future values cannot be boxed into any", s->line, s->column);

                    bool applyMask = static_cast<bool>(s->maskExpr);
                    if (applyMask) {
                        t = resolveAliasType(s->declaredType, s->line, s->column);
                    } else if (s->hasDeclaredType && globalMasks_.count(s->declaredType.base)) {
                        if (s->declaredType.pointers != 0 || s->declaredType.array)
                            fail("a reusable mask name cannot be combined with pointer or array modifiers", s->line, s->column);
                        const MaskDefinition& definition = globalMasks_.at(s->declaredType.base);
                        t = definition.outputType;
                        s->maskExpr = cloneMaskExpression(definition.expression);
                        applyMask = true;
                    } else if (s->hasDeclaredType) {
                        t = resolveAliasType(s->declaredType, s->line, s->column);
                        if (init != t && !(init.base == "null" && t.isNullable()) && t.base != "any")
                            fail("cannot initialize '" + s->name + "' of type " + t.str() + " with " + init.str(), s->line, s->column);
                    } else t = init;

                    if (applyMask) {
                        if (init.base == "Future")
                            fail("a mask cannot receive a Promise handle; await it before applying the mask", s->line, s->column);
                        s->maskInputSymbol = declareWithStorage(init);
                        bindMaskSelf(s->maskExpr, s->maskInputSymbol);
                        Type transformed = checkExpr(s->maskExpr);
                        if (transformed != t && !(transformed.base == "null" && t.isNullable()) && t.base != "any")
                            fail("mask for '" + s->name + "' returns " + transformed.str() + " but " + t.str() + " is required", s->line, s->column);
                    }
                } else {
                    if (s->maskExpr)
                        fail("a masked variable must have an initializer", s->line, s->column);
                    if (s->hasDeclaredType && globalMasks_.count(s->declaredType.base))
                        fail("a reusable mask variable must have an initializer", s->line, s->column);
                    t = s->declaredType;
                }
                t = resolveAliasType(t, s->line, s->column);
                if (t.base == "Future") {
                    if (!s->expr || s->expr->kind != Expr::Call)
                        fail("Future<T> variables must be initialized directly from an async function call", s->line, s->column);
                    auto asyncTarget = functions_.find(s->expr->resolvedName);
                    if (asyncTarget == functions_.end() || !asyncTarget->second->isAsync)
                        fail("Future<T> variables must be initialized from an async function", s->line, s->column);
                }
                if ((t.base == "void" && !t.array && t.pointers == 0) || t.base == "$unknown") fail("invalid variable type for '" + s->name + "'", s->line, s->column);
                if (!knownType(t)) fail("unknown variable type '" + t.str() + "'", s->line, s->column);
                s->declaredType = t;
                if (s->requestedStorageBytes != 0 && s->requestedStorageBytes < 8)
                    fail("byte reservation must be at least 8 bytes", s->line, s->column);
                s->symbol = declareSymbol(s->name, t, s->line, s->column);
                symbolStorageBytes_[s->symbol] = static_cast<size_t>(
                    s->requestedStorageBytes == 0 ? 8 : s->requestedStorageBytes);
                if (t.base == "Cont" && s->expr && !s->expr->resolvedName.empty()) {
                    auto target = functions_.find(s->expr->resolvedName);
                    if (target != functions_.end()) {
                        if (target->second->params.size() > 6)
                            fail("container functions support at most six parameters", s->line, s->column);
                        for (const auto& parameter : target->second->params) {
                            if (parameter.type.base == "float64" || parameter.type.base == "void")
                                fail("container parameters must use general-purpose-register ABI types", s->line, s->column);
                        }
                        if (target->second->returnType.base != "int" && target->second->returnType.base != "void")
                            fail("container functions must return int or void", s->line, s->column);
                    }
                    containerTargets_[s->symbol] = s->expr->resolvedName;
                } else if (t.base == "Cont" && s->expr && s->expr->kind == Expr::Name && s->expr->symbol >= 0) {
                    auto existing = containerTargets_.find(s->expr->symbol);
                    if (existing != containerTargets_.end()) containerTargets_[s->symbol] = existing->second;
                }
                break;
            }
            case Stmt::AliasDecl: {
                SymbolInfo* source = findSymbol(s->op);
                if (source && source->type.base == "Future")
                    fail("Future values cannot be aliased; use await on the original variable", s->line, s->column);
                s->symbol = declareAlias(s->name, s->op, s->line, s->column);
                break;
            }
            case Stmt::TypeAliasDecl:
                if (inFunction_ || scopes_.size() > 1)
                    fail("type aliases must be declared at top level", s->line, s->column);
                // Top-level aliases are registered before semantic analysis so they are available to functions.
                break;
            case Stmt::Assign: {
                Type target = checkLValue(s->expr);
                Type value = checkExpr(s->expr2);
                if (target.base == "Future" || value.base == "Future")
                    fail("Future values cannot be reassigned; initialize them directly from an async call", s->line, s->column);
                if (s->op == "=") {
                    if (target != value && !(value.base == "null" && target.isNullable()) && target.base != "any")
                        fail("cannot assign " + value.str() + " to " + target.str(), s->line, s->column);
                } else {
                    if (!target.isNumeric() || target != value) fail("compound assignment requires matching numeric types", s->line, s->column);
                    if (s->op == "%=" && target.base != "int") fail("'%=' requires int values", s->line, s->column);
                }
                break;
            }
            case Stmt::Inc: {
                Type t = checkLValue(s->expr);
                if (t.base != "int" || t.pointers) fail("increment and decrement require an int variable", s->line, s->column);
                break;
            }
            case Stmt::ExprStmt: {
                Type value = checkExpr(s->expr);
                if (value.base == "Future")
                    fail("async calls must be awaited or stored in a Future<T> variable", s->line, s->column);
                break;
            }
            case Stmt::Defer: {
                if (!s->expr || s->expr->kind != Expr::Call || !s->expr->left || s->expr->left->kind != Expr::Name)
                    fail("defer requires a direct named function call", s->line, s->column);
                if (s->expr->args.size() > 6) fail("defer supports at most six arguments", s->line, s->column);
                Type deferredType = checkExpr(s->expr);
                auto target = functions_.find(s->expr->resolvedName);
                if (target == functions_.end() || target->second->isExtern || deferredType.base != "void")
                    fail("defer currently requires a Forx function that returns void", s->line, s->column);
                break;
            }
            case Stmt::Trash: {
                if (!s->expr) fail("trash requires a value", s->line, s->column);
                Type discarded = checkExpr(s->expr);
                if (discarded.base == "Future") fail("Future values must be awaited, not discarded", s->line, s->column);
                if (discarded.base == "void") fail("trash cannot discard a void expression", s->line, s->column);
                break;
            }
            case Stmt::Return: {
                if (inWhenCallback_) fail("return is not allowed inside a when block", s->line, s->column);
                if (!inFunction_) fail("return cannot be used at the top level", s->line, s->column);
                Type value = s->expr ? checkExpr(s->expr) : Type{"void", 0};
                if (value.base == "Future") fail("functions cannot return Future values; await the Future first", s->line, s->column);
                currentFunction_->hasValueReturn = currentFunction_->hasValueReturn || (s->expr != nullptr);
                if (currentFunction_->returnType.base == "$unknown") currentFunction_->returnType = value;
                else if (currentFunction_->returnType.base == "any") {
                    if (value.base != "any" && value.base != "null") s->boxAnyReturn = true;
                } else if (currentFunction_->returnType != value)
                    fail("return type mismatch: expected " + currentFunction_->returnType.str() + ", got " + value.str(), s->line, s->column);
                break;
            }
            case Stmt::If: {
                Type cond = checkExpr(s->expr);
                if (cond.base != "bool" || cond.pointers) fail("if condition must be bool", s->line, s->column);
                const auto incomingFutureState = consumedFutureSymbols_;
                pushScope();
                for (const auto& child : s->body) checkStmt(child);
                s->scopeSymbols = scopeSymbols_.back();
                popScope();
                const auto thenFutureState = consumedFutureSymbols_;
                consumedFutureSymbols_ = incomingFutureState;
                if (!s->elseBody.empty()) {
                    pushScope();
                    for (const auto& child : s->elseBody) checkStmt(child);
                    s->elseScopeSymbols = scopeSymbols_.back();
                    popScope();
                }
                const auto elseFutureState = consumedFutureSymbols_;
                consumedFutureSymbols_ = incomingFutureState;
                consumedFutureSymbols_.insert(thenFutureState.begin(), thenFutureState.end());
                consumedFutureSymbols_.insert(elseFutureState.begin(), elseFutureState.end());
                break;
            }
            case Stmt::While: {
                ++loopDepth_;
                Type cond = checkExpr(s->expr);
                if (cond.base != "bool" || cond.pointers) fail("while condition must be bool", s->line, s->column);
                pushScope();
                for (const auto& child : s->body) checkStmt(child);
                s->scopeSymbols = scopeSymbols_.back();
                popScope();
                --loopDepth_;
                break;
            }
            case Stmt::For: {
                pushScope();
                if (s->init) checkStmt(s->init);
                ++loopDepth_;
                Type cond = checkExpr(s->expr);
                if (cond.base != "bool" || cond.pointers) fail("for condition must be bool", s->line, s->column);
                if (s->step) checkStmt(s->step);
                pushScope();
                for (const auto& child : s->body) checkStmt(child);
                s->bodyScopeSymbols = scopeSymbols_.back();
                popScope();
                --loopDepth_;
                s->scopeSymbols = scopeSymbols_.back();
                popScope();
                break;
            }
            case Stmt::Break:
                if (loopDepth_ == 0) fail("break can only be used inside a loop", s->line, s->column);
                break;
            case Stmt::Continue:
                if (loopDepth_ == 0) fail("continue can only be used inside a loop", s->line, s->column);
                break;
            case Stmt::Try: {
                const size_t symbolStart = inFunction_ ? currentFunction_->symbols.size() : mainSymbols_.size();
                pushScope();
                s->tryHandlerSymbol = declareWithStorage({"void", 0}, 48);
                if (s->init) checkStmt(s->init);
                else for (const auto& child : s->body) checkStmt(child);
                s->scopeSymbols = scopeSymbols_.back();
                const auto& allocatedSymbols = inFunction_ ? currentFunction_->symbols : mainSymbols_;
                for (size_t i = symbolStart; i < allocatedSymbols.size(); ++i)
                    s->scopeSymbols.push_back(allocatedSymbols[i]);
                popScope();

                pushScope();
                s->catchSymbol = declareSymbol(s->name, {"error", 0}, s->line, s->column);
                for (const auto& child : s->elseBody) checkStmt(child);
                s->elseScopeSymbols = scopeSymbols_.back();
                popScope();
                break;
            }
            case Stmt::Compare: {
                Type subject = checkExpr(s->expr);
                if (!(subject.isNumeric() || subject.base == "string" || subject.base == "bool" ||
                      subject.base == "error" || subject.isPointer() || subject.base == "null"))
                    fail("compare requires a scalar, string, error, or nullable value", s->line, s->column);
                pushScope();
                s->compareSymbol = declareWithStorage(subject);
                bool sawNoone = false;
                for (auto& arm : s->compareArms) {
                    if (arm.noone) {
                        if (sawNoone) fail("compare can contain only one 'noone' case", s->line, s->column);
                        sawNoone = true;
                    } else {
                        Type caseType = checkExpr(arm.value);
                        if (caseType != subject && !(caseType.base == "null" && subject.isNullable()))
                            fail("compare case type " + caseType.str() + " does not match " + subject.str(), s->line, s->column);
                    }
                }
                const auto afterCaseExpressions = consumedFutureSymbols_;
                auto mergedFutureState = afterCaseExpressions;
                for (auto& arm : s->compareArms) {
                    consumedFutureSymbols_ = afterCaseExpressions;
                    pushScope();
                    for (const auto& child : arm.body) checkStmt(child);
                    arm.scopeSymbols = scopeSymbols_.back();
                    popScope();
                    mergedFutureState.insert(consumedFutureSymbols_.begin(), consumedFutureSymbols_.end());
                }
                consumedFutureSymbols_ = std::move(mergedFutureState);
                s->scopeSymbols = scopeSymbols_.back();
                popScope();
                break;
            }
            case Stmt::When: {
                if (!s->expr || s->expr->kind != Expr::Name)
                    fail("when requires a named Promise variable", s->line, s->column);
                Type future = checkExpr(s->expr);
                if (future.base != "Future" || !future.futureInner)
                    fail("when expects a Promise<T> variable", s->line, s->column);
                const int promiseSymbol = s->expr->symbol;
                auto createdDepth = symbolLoopDepth_.find(promiseSymbol);
                if (createdDepth != symbolLoopDepth_.end() && loopDepth_ > createdDepth->second)
                    fail("a Promise created outside this loop cannot be registered repeatedly inside it", s->line, s->column);
                if (!consumedFutureSymbols_.insert(promiseSymbol).second)
                    fail("Promise has already been consumed by await or when", s->line, s->column);
                s->whenSymbol = promiseSymbol;
                s->whenResultType = *future.futureInner;

                std::unordered_set<int> parentVisible;
                for (const auto& scope : scopes_)
                    for (const auto& item : scope) parentVisible.insert(item.second.id);
                for (const auto& context : withFields_)
                    for (const auto& item : context) parentVisible.insert(item.second);

                std::vector<int> callbackSymbols;
                std::vector<int>* previousWhenLocals = activeWhenLocals_;
                const bool previousWhenCallback = inWhenCallback_;
                const int previousLoopDepth = loopDepth_;
                activeWhenLocals_ = &callbackSymbols;
                inWhenCallback_ = true;
                loopDepth_ = 0;
                pushScope();
                s->whenValueSymbol = declareSymbol(s->expr->text, s->whenResultType, s->line, s->column);
                for (const auto& child : s->body) checkStmt(child);
                s->whenScopeSymbols = scopeSymbols_.back();
                popScope();
                activeWhenLocals_ = previousWhenLocals;
                inWhenCallback_ = previousWhenCallback;
                loopDepth_ = previousLoopDepth;
                s->whenLocalSymbols = std::move(callbackSymbols);

                std::unordered_set<int> referenced;
                for (const auto& child : s->body) collectStmtSymbols(child, referenced);
                for (int symbol : referenced) {
                    if (!parentVisible.count(symbol) || symbol == promiseSymbol) continue;
                    const Type capturedType = symbolType(symbol);
                    if (capturedType.base == "Future")
                        fail("when blocks cannot capture another Promise handle", s->line, s->column);
                    s->whenCaptures.push_back(symbol);
                }
                std::sort(s->whenCaptures.begin(), s->whenCaptures.end());
                s->whenCaptures.erase(std::unique(s->whenCaptures.begin(), s->whenCaptures.end()), s->whenCaptures.end());

                size_t targetScope = 0;
                std::vector<int> lifetimeSymbols = s->whenCaptures;
                lifetimeSymbols.push_back(promiseSymbol);
                for (int symbol : lifetimeSymbols) {
                    bool found = false;
                    for (size_t i = 0; i < scopeSymbols_.size(); ++i) {
                        const auto& ids = scopeSymbols_[i];
                        if (std::find(ids.begin(), ids.end(), symbol) != ids.end()) {
                            targetScope = std::max(targetScope, i);
                            found = true;
                        }
                    }
                    if (!found) fail("internal error: when capture is outside its lexical scope", s->line, s->column);
                }
                s->whenContextSymbol = declareWithStorageAt(Type{"void", 1}, targetScope);
                s->whenLocalSymbols.push_back(s->whenContextSymbol);
                break;
            }
            case Stmt::With: {
                Type ownerType = checkExpr(s->expr);
                if (ownerType.pointers > 0 && ownerType.pointers == 1 && structs_.count(ownerType.base)) {
                    auto dereference = std::make_shared<Expr>();
                    dereference->kind = Expr::Unary;
                    dereference->text = "*";
                    dereference->left = s->expr;
                    dereference->line = s->line;
                    dereference->column = s->column;
                    s->expr = dereference;
                    ownerType = checkExpr(s->expr);
                }
                if (ownerType.array || ownerType.pointers != 0 || !structs_.count(ownerType.base))
                    fail("with requires a struct value or a pointer to a struct", s->line, s->column);

                const StructDef& definition = structs_.at(ownerType.base);
                if (s->name.empty()) {
                    for (const auto& field : definition.fields) {
                        for (const auto& context : withFields_) {
                            if (context.count(field.name))
                                fail("with contexts overlap on field '" + field.name +
                                     "'; use 'as' to keep one context explicitly named", s->line, s->column);
                        }
                    }
                }

                pushScope();
                s->withSymbol = declareWithStorage(ownerType);
                if (!s->name.empty()) {
                    auto& scope = scopes_.back();
                    if (scope.count(s->name))
                        fail("variable '" + s->name + "' is already declared in this scope", s->line, s->column);
                    scope[s->name] = {ownerType, s->withSymbol};
                } else {
                    std::unordered_map<std::string, int> bindings;
                    for (const auto& field : definition.fields) bindings[field.name] = s->withSymbol;
                    withFields_.push_back(std::move(bindings));
                }

                for (const auto& child : s->body) checkStmt(child);
                s->scopeSymbols = scopeSymbols_.back();
                if (s->name.empty()) withFields_.pop_back();
                popScope();
                break;
            }
        }
    }

    Type checkLValue(const ExprPtr& e) {
        if (e->kind == Expr::Name) return checkExpr(e);
        if (e->kind == Expr::Unary && (e->text == "*" || e->text == "&")) {
            Type value = checkExpr(e);
            if (e->text == "*" || e->dereferenceSyntax) return value;
        }
        if (e->kind == Expr::Index || e->kind == Expr::Member) return checkExpr(e);
        fail("assignment target must be a variable, array element, struct field, or dereferenced pointer", e->line, e->column);
    }
};

class CodeGenerator {
public:
    CodeGenerator(const LoadedProject& project, const SemanticAnalyzer& sema)
        : project_(project), sema_(sema) {}

    std::string generate() {
        for (const auto& p : project_.ordered) {
            for (const auto& fn : p->functions) collectWhenStatements(fn->body);
            collectWhenStatements(p->statements);
        }
        for (const auto& p : project_.ordered) {
            for (const auto& fn : p->functions) if (!fn->isExtern) genFunction(*fn);
        }
        genMain();
        for (const auto& statement : whenStatements_) genWhenCallback(statement);
        std::ostringstream out;
        out << ".intel_syntax noprefix\n";
        out << ".section .rodata\n" << data_.str();
        out << ".section .bss\n";
        out << ".align 8\n__fg_scan_i64: .zero 8\n__fg_scan_f64: .zero 8\n__fg_inputbuf: .zero 4096\n__forx_ipcheck_buffer: .zero 4\n";
        out << ".text\n";
        for (const auto& p : project_.ordered) for (const auto& fn : p->functions) {
            if (!fn->isExtern) continue;
#if defined(_WIN32)
            out << ".extern __forx_msvc_external_" << fn->externalSymbol << "\n";
#else
            out << ".extern " << fn->externalSymbol << "\n";
#endif
        }
        out << ".extern forx_handler_get\n.extern forx_handler_set\n.extern forx_panic_exit\n.extern forx_net_init\n.extern printf\n.extern sleep\n.extern usleep\n.extern forx_container_run\n.extern forx_container_wait\n.extern forx_container_is_running\n.extern forx_container_is_finished\n.extern forx_container_result\n.extern forx_container_finish\n.extern forx_container_when\n.extern forx_container_when_wait_all\n.extern forx_container_cancel\n.extern forx_container_release\n.extern scanf\n.extern fgets\n.extern strlen\n.extern malloc\n.extern calloc\n.extern realloc\n.extern free\n.extern forx_gc_init\n.extern forx_gc_shutdown\n.extern forx_gc_alloc\n.extern forx_gc_calloc\n.extern forx_gc_realloc\n.extern forx_gc_free\n.extern forx_gc_collect\n.extern forx_gc_bytes\n.extern forx_gc_objects\n.extern forx_defer_mark\n.extern forx_defer_push\n.extern forx_defer_run\n.extern memset\n.extern memcpy\n.extern memmove\n.extern strcpy\n.extern strcat\n.extern stdin\n.extern socket\n.extern bind\n.extern listen\n.extern accept\n.extern recv\n.extern send\n.extern close\n.extern htons\n.extern inet_pton\n.extern connect\n.extern snprintf\n.extern setsockopt\n.extern forx_fs_open\n.extern forx_fs_is_open\n.extern forx_fs_read\n.extern forx_fs_write\n.extern forx_fs_close\n.extern rand\n.extern srand\n.extern llabs\n.extern fabs\n.extern fmin\n.extern fmax\n.extern sqrt\n.extern pow\n.extern floor\n.extern ceil\n.extern round\n.extern sin\n.extern cos\n.extern tan\n.extern log\n.extern exp\n.extern forx_net_connect_host\n.extern forx_net_udp_connect_host\n.extern forx_net_socket6\n.extern forx_net_bind_host\n.extern forx_net_send_to\n.extern forx_net_recv_from\n.extern forx_net_shutdown\n.extern forx_net_send_all\n.extern forx_tls_client\n.extern forx_tls_server\n.extern forx_tls_read\n.extern forx_tls_write\n.extern forx_tls_close\n.extern forx_ws_accept\n.extern forx_ws_connect\n.extern forx_ws_write_client\n.extern forx_ws_read\n.extern forx_ws_write\n.extern forx_http_parse\n.extern forx_http_method\n.extern forx_http_path\n.extern forx_http_body\n.extern forx_http_header\n.extern forx_http_request_free\n.extern forx_http_send_request\n.extern forx_http_route_add\n.extern forx_http_dispatch\n.extern forx_http_use_header\n.extern forx_http_respond_full\n";
#if defined(_WIN32)
        out << ".extern forx_sysv_print_string\n.extern forx_sysv_print_f64\n.extern forx_sysv_print_bool\n.extern forx_sysv_print_error\n.extern forx_sysv_print_i64\n.extern forx_sysv_print_newline\n.extern forx_sysv_scan_i64\n.extern forx_sysv_scan_f64\n.extern __forx_any_print\n";
#endif
        out << text_.str();
        out << runtimeAssembly();
        out << ".section .note.GNU-stack,\"\",@progbits\n";
        return out.str();
    }

private:
    const LoadedProject& project_;
    const SemanticAnalyzer& sema_;
    std::ostringstream data_;
    std::ostringstream text_;
    std::unordered_map<std::string, std::string> stringLabels_;
    std::unordered_map<uint64_t, std::string> floatLabels_;
    std::unordered_map<int, int> offsets_;
    int nextDataLabel_ = 0;
    int nextCodeLabel_ = 0;
    int stackDepth_ = 0;
    size_t assignedFrameBytes_ = 0;
    std::string returnLabel_;
    int currentDeferMarkOffset_ = 0;
    std::vector<int> currentSymbols_;
    struct LoopTarget {
        std::string breakLabel;
        std::string continueLabel;
        size_t breakScopeDepth = 0;
        size_t continueScopeDepth = 0;
        size_t tryDepth = 0;
    };
    std::vector<LoopTarget> loopTargets_;
    std::vector<int> activeTryHandlerSymbols_;
    std::vector<std::vector<int>> activeScopeSymbols_;
    std::vector<StmtPtr> whenStatements_;
    std::unordered_map<const Stmt*, std::string> whenLabels_;

    void collectWhenStatements(const std::vector<StmtPtr>& statements) {
        for (const auto& statement : statements) {
            if (!statement) continue;
            if (statement->kind == Stmt::When && !whenLabels_.count(statement.get())) {
                whenLabels_[statement.get()] = newLabel("when_callback");
                whenStatements_.push_back(statement);
            }
            if (statement->init) collectWhenStatements({statement->init});
            if (statement->step) collectWhenStatements({statement->step});
            collectWhenStatements(statement->body);
            collectWhenStatements(statement->elseBody);
            for (const auto& arm : statement->compareArms)
                collectWhenStatements(arm.body);
        }
    }

    void emitClearScopesTo(size_t depth) {
        for (size_t i = activeScopeSymbols_.size(); i > depth; --i)
            emitClearSymbols(activeScopeSymbols_[i - 1]);
    }

    void emitRestoreTryHandlers(size_t keepDepth = 0) {
        for (size_t i = activeTryHandlerSymbols_.size(); i > keepDepth; --i) {
            const int off = offsetOf(activeTryHandlerSymbols_[i - 1]);
            text_ << "  mov r11, QWORD PTR [rbp-" << off << "]\n";
            text_ << "  mov rdi, r11\n"; emitCall("forx_handler_set");
        }
    }

    std::string stringLabel(const std::string& value) {
        auto found = stringLabels_.find(value);
        if (found != stringLabels_.end()) return found->second;
        std::string label = ".Lfg_str_" + std::to_string(nextDataLabel_++);
        stringLabels_[value] = label;
        data_ << label << ": .string " << asmString(value) << "\n";
        return label;
    }
    std::string floatLabel(double value) {
        uint64_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        auto found = floatLabels_.find(bits);
        if (found != floatLabels_.end()) return found->second;
        std::string label = ".Lfg_f64_" + std::to_string(nextDataLabel_++);
        floatLabels_[bits] = label;
        data_ << ".align 8\n" << label << ": .quad 0x" << std::hex << bits << std::dec << "\n";
        return label;
    }
    static std::string asmString(const std::string& s) {
        std::ostringstream out;
        out << '"';
        for (unsigned char c : s) {
            switch (c) {
                case '\n': out << "\\n"; break;
                case '\r': out << "\\r"; break;
                case '\t': out << "\\t"; break;
                case '\\': out << "\\\\"; break;
                case '"': out << "\\\""; break;
                default:
                    if (c < 32 || c >= 127) out << "\\" << std::oct << std::setw(3) << std::setfill('0') << static_cast<int>(c) << std::dec;
                    else out << static_cast<char>(c);
            }
        }
        out << '"';
        return out.str();
    }
    std::string newLabel(const std::string& prefix) { return ".Lfg_" + prefix + "_" + std::to_string(nextCodeLabel_++); }
    static std::string functionLabel(const std::string& name) {
        static const char* hex = "0123456789abcdef";
        std::string out = "__fg_fn_";
        for (unsigned char c : name) {
            out += hex[(c >> 4) & 0x0f];
            out += hex[c & 0x0f];
        }
        return out;
    }
    int frameSize(size_t bytes) const { return static_cast<int>((bytes + 15) & ~size_t(15)); }
    void emitPush(const std::string& reg) { text_ << "  push " << reg << "\n"; stackDepth_ += 8; }
    void emitPop(const std::string& reg) { text_ << "  pop " << reg << "\n"; stackDepth_ -= 8; }
    void emitCall(const std::string& name) {
        int pad = (16 - (stackDepth_ % 16)) % 16;
        if (pad) { text_ << "  sub rsp, " << pad << "\n"; stackDepth_ += pad; }
        text_ << "  call " << name << "\n";
        if (pad) { text_ << "  add rsp, " << pad << "\n"; stackDepth_ -= pad; }
    }
    int offsetOf(int symbol) const {
        auto it = offsets_.find(symbol);
        if (it == offsets_.end()) throw std::runtime_error("internal compiler error: missing stack slot");
        return it->second;
    }
    void assignOffsets(const std::vector<int>& symbols) {
        offsets_.clear();
        assignedFrameBytes_ = 0;
        for (int id : symbols) {
            offsets_[id] = static_cast<int>(assignedFrameBytes_ + 8);
            const size_t bytes = std::max<size_t>(8, sema_.storageBytesForSymbol(id));
            assignedFrameBytes_ = (assignedFrameBytes_ + bytes + 7) & ~size_t(7);
            if (assignedFrameBytes_ > static_cast<size_t>(INT32_MAX - 16))
                throw std::runtime_error("stack frame exceeds supported size");
        }
    }

    int hiddenSlotOffset() const { return static_cast<int>(assignedFrameBytes_ + 8); }

    void emitClearSymbols(const std::vector<int>& symbols) {
        std::unordered_set<int> cleared;
        for (int symbol : symbols) {
            if (!cleared.insert(symbol).second) continue;
            const int offset = offsetOf(symbol);
            if (sema_.symbolType(symbol).base == "Future") {
                const std::string skipRelease = newLabel("future_released");
                text_ << "  mov rdi, QWORD PTR [rbp-" << offset << "]\n";
                text_ << "  test rdi, rdi\n  jz " << skipRelease << "\n";
                emitCall("forx_container_release");
                text_ << "  mov QWORD PTR [rbp-" << offset << "], 0\n" << skipRelease << ":\n";
                continue;
            }
            if (!sema_.isManagedReferenceSymbol(symbol)) continue;
            text_ << "  mov QWORD PTR [rbp-" << offset << "], 0\n";
        }
    }

    void emitClearCurrentSymbols() { emitClearSymbols(currentSymbols_); }

    void emitRunDefers() {
        text_ << "  mov rdi, QWORD PTR [rbp-" << currentDeferMarkOffset_ << "]\n";
        emitCall("forx_defer_run");
    }

    void genFunction(const Function& fn) {
        assignOffsets(fn.symbols);
        currentSymbols_ = fn.symbols;
        currentDeferMarkOffset_ = hiddenSlotOffset();
        stackDepth_ = 0;
        loopTargets_.clear();
        activeTryHandlerSymbols_.clear();
        activeScopeSymbols_.clear();
        const int frame = frameSize(assignedFrameBytes_ + 8);
        const std::string scopedName = fn.methodOwner.empty() ? fn.name : fn.methodOwner + "." + fn.name;
        const std::string qualifiedName = fn.module.empty() ? scopedName : fn.module + "." + scopedName;
        const std::string label = functionLabel(qualifiedName);
        returnLabel_ = newLabel("return");
        text_ << ".globl " << label << "\n.type " << label << ", @function\n" << label << ":\n";
        text_ << "  push rbp\n  mov rbp, rsp\n";
        if (frame) text_ << "  sub rsp, " << frame << "\n";
        static const char* argRegs[] = {"rdi", "rsi", "rdx", "rcx", "r8", "r9"};
        for (size_t i = 0; i < fn.params.size(); ++i) {
            int off = offsetOf(fn.params[i].symbol);
            if (i < 6) text_ << "  mov QWORD PTR [rbp-" << off << "], " << argRegs[i] << "\n";
        }
        emitCall("forx_defer_mark");
        text_ << "  mov QWORD PTR [rbp-" << currentDeferMarkOffset_ << "], rax\n";
        for (const auto& stmt : fn.body) genStmt(stmt);
        text_ << "  xor eax, eax\n";
        emitPush("rax");
        emitRunDefers();
        emitClearCurrentSymbols();
        emitPop("rax");
        text_ << returnLabel_ << ":\n  leave\n  ret\n.size " << label << ", .-" << label << "\n";
    }

    void genMain() {
        assignOffsets(sema_.mainSymbols());
        currentSymbols_ = sema_.mainSymbols();
        currentDeferMarkOffset_ = hiddenSlotOffset();
        stackDepth_ = 0;
        loopTargets_.clear();
        activeTryHandlerSymbols_.clear();
        activeScopeSymbols_.clear();
        const int frame = frameSize(assignedFrameBytes_ + 8);
        text_ << ".globl __forx_main_sysv\n.type __forx_main_sysv, @function\n__forx_main_sysv:\n";
        text_ << "  push rbp\n  mov rbp, rsp\n";
        if (frame) text_ << "  sub rsp, " << frame << "\n";
        emitCall("forx_gc_init");
        if (project_.netImported) emitCall("forx_net_init");
        emitCall("forx_defer_mark");
        text_ << "  mov QWORD PTR [rbp-" << currentDeferMarkOffset_ << "], rax\n";
        for (const auto& stmt : project_.root->statements) genStmt(stmt);
        text_ << "  xor eax, eax\n";
        emitPush("rax");
        emitRunDefers();
        emitClearCurrentSymbols();
        if (project_.containerUsed) emitCall("forx_container_when_wait_all");
        emitCall("forx_gc_shutdown");
        emitPop("rax");
        // Successful program exit is independent of values returned by cleanup helpers.
        text_ << "  xor eax, eax\n";
        text_ << "  leave\n  ret\n.size __forx_main_sysv, .-__forx_main_sysv\n";
    }

    void genWhenCallback(const StmtPtr& statement) {
        std::vector<int> callbackSymbols;
        std::unordered_set<int> seen;
        auto append = [&](int symbol) {
            if (symbol >= 0 && seen.insert(symbol).second) callbackSymbols.push_back(symbol);
        };
        append(statement->whenContextSymbol);
        for (int symbol : statement->whenCaptures) append(symbol);
        for (int symbol : statement->whenLocalSymbols) append(symbol);
        assignOffsets(callbackSymbols);
        currentSymbols_ = callbackSymbols;
        currentDeferMarkOffset_ = hiddenSlotOffset();
        stackDepth_ = 0;
        loopTargets_.clear();
        activeTryHandlerSymbols_.clear();
        activeScopeSymbols_.clear();
        const int frame = frameSize(assignedFrameBytes_ + 8);
        const std::string label = whenLabels_.at(statement.get());
        text_ << label << ":\n  push rbp\n  mov rbp, rsp\n";
        if (frame) text_ << "  sub rsp, " << frame << "\n";
        text_ << "  mov QWORD PTR [rbp-" << offsetOf(statement->whenContextSymbol) << "], rdi\n";
        emitCall("forx_defer_mark");
        text_ << "  mov QWORD PTR [rbp-" << currentDeferMarkOffset_ << "], rax\n";

        for (size_t i = 0; i < statement->whenCaptures.size(); ++i) {
            const int symbol = statement->whenCaptures[i];
            text_ << "  mov r11, QWORD PTR [rbp-" << offsetOf(statement->whenContextSymbol) << "]\n"
                  << "  mov rax, QWORD PTR [r11+" << ((i + 1) * 8) << "]\n"
                  << "  mov QWORD PTR [rbp-" << offsetOf(symbol) << "], rax\n";
        }

        text_ << "  mov r11, QWORD PTR [rbp-" << offsetOf(statement->whenContextSymbol) << "]\n"
              << "  mov rdi, QWORD PTR [r11]\n";
        emitCall("forx_container_result");
        text_ << "  mov QWORD PTR [rbp-" << offsetOf(statement->whenValueSymbol) << "], rax\n";

        activeScopeSymbols_.push_back(statement->whenScopeSymbols);
        for (const auto& child : statement->body) genStmt(child);
        activeScopeSymbols_.pop_back();

        text_ << "  xor eax, eax\n";
        emitPush("rax");
        emitRunDefers();
        emitClearCurrentSymbols();
        emitPop("rax");
        text_ << "  leave\n  ret\n";
    }

    void genStmt(const StmtPtr& s) {
        switch (s->kind) {
            case Stmt::Block:
                activeScopeSymbols_.push_back(s->scopeSymbols);
                for (const auto& child : s->body) genStmt(child);
                emitClearSymbols(s->scopeSymbols);
                activeScopeSymbols_.pop_back();
                break;
            case Stmt::VarDecl: {
                int off = offsetOf(s->symbol);
                // Initialize Future slots before scheduling. If task allocation fails
                // and a surrounding try/catch handles the panic, scope cleanup must
                // never interpret uninitialized stack bytes as a task handle.
                if (s->expr && s->expr->type.base == "Future")
                    text_ << "  mov QWORD PTR [rbp-" << off << "], 0\n";
                if (s->expr && s->maskExpr) {
                    text_ << "  mov QWORD PTR [rbp-" << offsetOf(s->maskInputSymbol) << "], 0\n";
                    genExpr(s->expr);
                    text_ << "  mov QWORD PTR [rbp-" << offsetOf(s->maskInputSymbol) << "], rax\n";
                    if (s->declaredType.base == "any" && s->maskExpr->type.base != "any" && s->maskExpr->type.base != "null")
                        genAnyBox(s->maskExpr);
                    else
                        genExpr(s->maskExpr);
                } else if (s->expr) {
                    if (s->declaredType.base == "any" && s->expr->type.base != "any" && s->expr->type.base != "null") genAnyBox(s->expr);
                    else genExpr(s->expr);
                }
                else if (sema_.structSize(s->declaredType.base) > 0 && !s->declaredType.array) {
                    text_ << "  mov edi, 1\n  mov esi, " << sema_.structSize(s->declaredType.base) << "\n";
                    emitCall("forx_gc_calloc");
                    text_ << "  test rax, rax\n  jz __forx_alloc_panic\n";
                } else text_ << "  xor eax, eax\n";
                text_ << "  mov QWORD PTR [rbp-" << off << "], rax\n";
                break;
            }
            case Stmt::AliasDecl:
                // Aliases share the original variable's stack slot; no copy is emitted.
                break;
            case Stmt::TypeAliasDecl:
                // vartype aliases are compile-time metadata and occupy no runtime storage.
                break;
            case Stmt::Assign: {
                if (s->expr->kind == Expr::Name) {
                    int off = offsetOf(s->expr->symbol);
                    if (s->op == "=") {
                        if (s->expr->type.base == "any" && s->expr2->type.base != "any" && s->expr2->type.base != "null") genAnyBox(s->expr2);
                        else genExpr(s->expr2);
                    } else {
                        const auto rhsConstant = constantInteger(s->expr2);
                        const bool directAddSub = s->expr->type.isNumeric() && s->expr->type.base == "int" &&
                            (s->op == "+=" || s->op == "-=") && rhsConstant &&
                            fitsSignedImmediate32(*rhsConstant);
                        if (directAddSub) {
                            text_ << "  " << (s->op == "+=" ? "add" : "sub")
                                  << " QWORD PTR [rbp-" << off << "], " << *rhsConstant
                                  << "\n  jo __forx_arithmetic_panic\n";
                        } else {
                            text_ << "  mov rax, QWORD PTR [rbp-" << off << "]\n";
                            emitPush("rax"); genExpr(s->expr2); text_ << "  mov rcx, rax\n"; emitPop("rax");
                            emitArithmetic(s->op.substr(0, 1), s->expr->type);
                            text_ << "  mov QWORD PTR [rbp-" << off << "], rax\n";
                        }
                    }
                    if (s->op == "=")
                        text_ << "  mov QWORD PTR [rbp-" << off << "], rax\n";
                } else {
                    genLValueAddress(s->expr);
                    emitPush("rax");
                    if (s->op == "=") {
                        if (s->expr->type.base == "any" && s->expr2->type.base != "any" && s->expr2->type.base != "null") genAnyBox(s->expr2);
                        else genExpr(s->expr2);
                    } else {
                        emitPop("rcx"); text_ << "  mov rax, QWORD PTR [rcx]\n";
                        emitPush("rcx"); emitPush("rax"); genExpr(s->expr2);
                        text_ << "  mov rcx, rax\n"; emitPop("rax");
                        emitArithmetic(s->op.substr(0, 1), s->expr->type);
                    }
                    emitPop("rcx"); text_ << "  mov QWORD PTR [rcx], rax\n";
                }
                break;
            }
            case Stmt::Inc: {
                if (s->expr->kind == Expr::Name) {
                    int off = offsetOf(s->expr->symbol);
                    text_ << "  " << (s->op == "++" ? "inc" : "dec") << " QWORD PTR [rbp-" << off << "]\n";
                } else {
                    genLValueAddress(s->expr);
                    text_ << "  " << (s->op == "++" ? "inc" : "dec") << " QWORD PTR [rax]\n";
                }
                break;
            }
            case Stmt::ExprStmt:
                genExpr(s->expr);
                break;
            case Stmt::Defer: {
                const Function* target = nullptr;
                auto targetIt = sema_.functions().find(s->expr->resolvedName);
                if (targetIt != sema_.functions().end()) target = targetIt->second.get();
                const size_t bytes = 48;
                text_ << "  sub rsp, " << bytes << "\n";
                stackDepth_ += static_cast<int>(bytes);
                for (size_t i = 0; i < s->expr->args.size(); ++i) {
                    const auto& arg = s->expr->args[i];
                    if (target && i < target->params.size() && target->params[i].type.base == "any" && arg->type.base != "any" && arg->type.base != "null") genAnyBox(arg);
                    else genExpr(arg);
                    text_ << "  mov QWORD PTR [rsp+" << (i * 8) << "], rax\n";
                }
                const std::string targetLabel = target && target->isExtern
#if defined(_WIN32)
                    ? "__forx_msvc_external_" + target->externalSymbol : functionLabel(s->expr->resolvedName);
#else
                    ? target->externalSymbol : functionLabel(s->expr->resolvedName);
#endif
                text_ << "  lea rdi, [rip+" << targetLabel << "]\n  mov rsi, " << s->expr->args.size() << "\n  mov rdx, rsp\n";
                emitCall("forx_defer_push");
                text_ << "  add rsp, " << bytes << "\n";
                stackDepth_ -= static_cast<int>(bytes);
                break;
            }
            case Stmt::Trash: {
                if (s->expr->kind == Expr::Name && s->expr->symbol >= 0) {
                    const int symbol = s->expr->symbol;
                    const Type valueType = sema_.symbolType(symbol);
                    const int slot = offsetOf(symbol);
                    if (valueType.base == "File") {
                        text_ << "  mov rdi, QWORD PTR [rbp-" << slot << "]\n";
                        emitCall("forx_fs_close");
                    } else if (valueType.base == "ContRun") {
                        text_ << "  mov rdi, QWORD PTR [rbp-" << slot << "]\n";
                        emitCall("forx_container_release");
                    }
                    text_ << "  mov QWORD PTR [rbp-" << slot << "], 0\n";
                } else if (s->expr->kind == Expr::Index || s->expr->kind == Expr::Member ||
                           (s->expr->kind == Expr::Unary && (s->expr->text == "*" || s->expr->dereferenceSyntax))) {
                    genLValueAddress(s->expr);
                    if (s->expr->type.base == "File") {
                        text_ << "  mov rdi, QWORD PTR [rax]\n";
                        emitCall("forx_fs_close");
                    } else if (s->expr->type.base == "ContRun") {
                        text_ << "  mov rdi, QWORD PTR [rax]\n";
                        emitCall("forx_container_release");
                    }
                    // Recompute the lvalue address after a possible call, then clear its slot.
                    genLValueAddress(s->expr);
                    text_ << "  mov QWORD PTR [rax], 0\n";
                } else {
                    genExpr(s->expr);
                    text_ << "  xor eax, eax\n";
                }
                break;
            }
            case Stmt::Break:
            case Stmt::Continue: {
                if (loopTargets_.empty()) throw std::runtime_error("internal compiler error: loop transfer without target");
                const LoopTarget& target = loopTargets_.back();
                emitClearScopesTo(s->kind == Stmt::Break ? target.breakScopeDepth : target.continueScopeDepth);
                emitRestoreTryHandlers(target.tryDepth);
                text_ << "  jmp " << (s->kind == Stmt::Break ? target.breakLabel : target.continueLabel) << "\n";
                break;
            }
            case Stmt::Return:
                if (s->expr) {
                    if (s->boxAnyReturn) genAnyBox(s->expr);
                    else genExpr(s->expr);
                } else text_ << "  xor eax, eax\n";
                emitPush("rax");
                emitRunDefers();
                emitClearCurrentSymbols();
                emitPop("rax");
                emitRestoreTryHandlers();
                text_ << "  jmp " << returnLabel_ << "\n";
                break;
            case Stmt::If: {
                std::string elseLabel = newLabel("else");
                std::string endLabel = newLabel("endif");
                genExpr(s->expr);
                text_ << "  test rax, rax\n  jz " << elseLabel << "\n";
                activeScopeSymbols_.push_back(s->scopeSymbols);
                for (const auto& child : s->body) genStmt(child);
                emitClearSymbols(s->scopeSymbols);
                activeScopeSymbols_.pop_back();
                text_ << "  jmp " << endLabel << "\n" << elseLabel << ":\n";
                activeScopeSymbols_.push_back(s->elseScopeSymbols);
                for (const auto& child : s->elseBody) genStmt(child);
                emitClearSymbols(s->elseScopeSymbols);
                activeScopeSymbols_.pop_back();
                text_ << endLabel << ":\n";
                break;
            }
            case Stmt::While: {
                std::string start = newLabel("while");
                std::string end = newLabel("endwhile");
                text_ << start << ":\n";
                genExpr(s->expr);
                text_ << "  test rax, rax\n  jz " << end << "\n";
                const size_t loopScopeDepth = activeScopeSymbols_.size();
                loopTargets_.push_back({end, start, loopScopeDepth, loopScopeDepth, activeTryHandlerSymbols_.size()});
                activeScopeSymbols_.push_back(s->scopeSymbols);
                for (const auto& child : s->body) genStmt(child);
                emitClearSymbols(s->scopeSymbols);
                activeScopeSymbols_.pop_back();
                loopTargets_.pop_back();
                text_ << "  jmp " << start << "\n" << end << ":\n";
                break;
            }
            case Stmt::For: {
                std::string start = newLabel("for");
                std::string stepLabel = newLabel("for_step");
                std::string end = newLabel("endfor");
                const size_t breakScopeDepth = activeScopeSymbols_.size();
                activeScopeSymbols_.push_back(s->scopeSymbols);
                if (s->init) genStmt(s->init);
                text_ << start << ":\n";
                genExpr(s->expr);
                text_ << "  test rax, rax\n  jz " << end << "\n";
                const size_t continueScopeDepth = activeScopeSymbols_.size();
                loopTargets_.push_back({end, stepLabel, breakScopeDepth, continueScopeDepth, activeTryHandlerSymbols_.size()});
                activeScopeSymbols_.push_back(s->bodyScopeSymbols);
                for (const auto& child : s->body) genStmt(child);
                emitClearSymbols(s->bodyScopeSymbols);
                activeScopeSymbols_.pop_back();
                loopTargets_.pop_back();
                text_ << stepLabel << ":\n";
                if (s->step) genStmt(s->step);
                text_ << "  jmp " << start << "\n" << end << ":\n";
                emitClearSymbols(s->scopeSymbols);
                activeScopeSymbols_.pop_back();
                break;
            }
            case Stmt::When: {
                const int contextOffset = offsetOf(s->whenContextSymbol);
                const int promiseOffset = offsetOf(s->whenSymbol);
                const size_t contextBytes = (s->whenCaptures.size() + 1) * sizeof(uint64_t);
                text_ << "  mov edi, 1\n  mov esi, " << contextBytes << "\n";
                emitCall("forx_gc_calloc");
                text_ << "  test rax, rax\n  jz __forx_alloc_panic\n";
                text_ << "  mov QWORD PTR [rbp-" << contextOffset << "], rax\n";
                genExpr(s->expr);
                text_ << "  mov r11, QWORD PTR [rbp-" << contextOffset << "]\n"
                      << "  mov QWORD PTR [r11], rax\n";
                for (size_t i = 0; i < s->whenCaptures.size(); ++i) {
                    text_ << "  mov rax, QWORD PTR [rbp-" << offsetOf(s->whenCaptures[i]) << "]\n"
                          << "  mov r11, QWORD PTR [rbp-" << contextOffset << "]\n"
                          << "  mov QWORD PTR [r11+" << ((i + 1) * 8) << "], rax\n";
                }
                text_ << "  mov rdi, QWORD PTR [rbp-" << promiseOffset << "]\n"
                      << "  lea rsi, [rip+" << whenLabels_.at(s.get()) << "]\n"
                      << "  mov rdx, QWORD PTR [rbp-" << contextOffset << "]\n";
                emitCall("forx_container_when");
                text_ << "  test eax, eax\n  jnz __forx_null_panic\n"
                      << "  mov QWORD PTR [rbp-" << promiseOffset << "], 0\n"
                      << "  mov QWORD PTR [rbp-" << contextOffset << "], 0\n";
                break;
            }
            case Stmt::With: {
                genExpr(s->expr);
                text_ << "  mov QWORD PTR [rbp-" << offsetOf(s->withSymbol) << "], rax\n";
                activeScopeSymbols_.push_back(s->scopeSymbols);
                for (const auto& child : s->body) genStmt(child);
                emitClearSymbols(s->scopeSymbols);
                activeScopeSymbols_.pop_back();
                break;
            }
            case Stmt::Try: {
                const int handlerOff = offsetOf(s->tryHandlerSymbol);
                const int catchOff = offsetOf(s->catchSymbol);
                const std::string catchLabel = newLabel("catch");
                const std::string endLabel = newLabel("endtry");
                emitCall("forx_handler_get");
                text_ << "  mov QWORD PTR [rbp-" << handlerOff << "], rax\n";
                text_ << "  mov QWORD PTR [rbp-" << (handlerOff + 8) << "], rbp\n";
                text_ << "  mov QWORD PTR [rbp-" << (handlerOff + 16) << "], rsp\n";
                text_ << "  lea rax, [rip+" << catchLabel << "]\n";
                text_ << "  mov QWORD PTR [rbp-" << (handlerOff + 24) << "], rax\n";
                text_ << "  lea rax, [rbp-" << catchOff << "]\n";
                text_ << "  mov QWORD PTR [rbp-" << (handlerOff + 32) << "], rax\n";
                emitCall("forx_defer_mark");
                text_ << "  mov QWORD PTR [rbp-" << (handlerOff + 40) << "], rax\n";
                text_ << "  lea rax, [rbp-" << handlerOff << "]\n";
                text_ << "  mov rdi, rax\n"; emitCall("forx_handler_set");
                activeTryHandlerSymbols_.push_back(s->tryHandlerSymbol);
                activeScopeSymbols_.push_back(s->scopeSymbols);
                if (s->init) genStmt(s->init);
                else for (const auto& child : s->body) genStmt(child);
                activeScopeSymbols_.pop_back();
                activeTryHandlerSymbols_.pop_back();
                text_ << "  mov rax, QWORD PTR [rbp-" << handlerOff << "]\n";
                text_ << "  mov rdi, rax\n"; emitCall("forx_handler_set");
                emitClearSymbols(s->scopeSymbols);
                text_ << "  jmp " << endLabel << "\n" << catchLabel << ":\n";
                emitClearSymbols(s->scopeSymbols);
                activeScopeSymbols_.push_back(s->elseScopeSymbols);
                for (const auto& child : s->elseBody) genStmt(child);
                emitClearSymbols(s->elseScopeSymbols);
                activeScopeSymbols_.pop_back();
                text_ << endLabel << ":\n";
                break;
            }
            case Stmt::Compare: {
                const int subjectOff = offsetOf(s->compareSymbol);
                const std::string endLabel = newLabel("endcompare");
                std::vector<std::string> armLabels;
                int defaultArm = -1;
                for (size_t i = 0; i < s->compareArms.size(); ++i) {
                    armLabels.push_back(newLabel("compare_case"));
                    if (s->compareArms[i].noone) defaultArm = static_cast<int>(i);
                }
                activeScopeSymbols_.push_back(s->scopeSymbols);
                genExpr(s->expr);
                text_ << "  mov QWORD PTR [rbp-" << subjectOff << "], rax\n";
                for (size_t i = 0; i < s->compareArms.size(); ++i) {
                    const auto& arm = s->compareArms[i];
                    if (arm.noone) continue;
                    const Type subjectType = sema_.symbolType(s->compareSymbol);
                    if (subjectType.base == "string" && arm.value->kind == Expr::StringLiteral) {
                        const std::string leftOk = newLabel("compare_string_subject");
                        const std::string empty = stringLabel("");
                        const std::string value = stringLabel(arm.value->text);
                        text_ << "  mov rdi, QWORD PTR [rbp-" << subjectOff << "]\n"
                              << "  test rdi, rdi\n  jnz " << leftOk << "\n"
                              << "  lea rdi, [rip+" << empty << "]\n"
                              << leftOk << ":\n"
                              << "  lea rsi, [rip+" << value << "]\n";
                        emitCall("strcmp@PLT");
                        text_ << "  test eax, eax\n  je " << armLabels[i] << "\n";
                        continue;
                    }

                    const bool rawScalar = subjectType.base == "int" || subjectType.base == "bool" ||
                        subjectType.base == "error" || subjectType.base == "null" || subjectType.isPointer();
                    const auto constant = rawScalar ? constantInteger(arm.value) : std::nullopt;
                    if (constant) {
                        if (fitsSignedImmediate32(*constant)) {
                            text_ << "  cmp QWORD PTR [rbp-" << subjectOff << "], " << *constant << "\n";
                        } else {
                            text_ << "  movabs r11, " << *constant << "\n"
                                  << "  cmp QWORD PTR [rbp-" << subjectOff << "], r11\n";
                        }
                        text_ << "  je " << armLabels[i] << "\n";
                        continue;
                    }

                    auto lhs = std::make_shared<Expr>();
                    lhs->kind = Expr::Name;
                    lhs->text = "<compare>";
                    lhs->symbol = s->compareSymbol;
                    lhs->type = subjectType;
                    lhs->line = s->line;
                    lhs->column = s->column;
                    auto equality = std::make_shared<Expr>();
                    equality->kind = Expr::Binary;
                    equality->text = "==";
                    equality->left = lhs;
                    equality->right = arm.value;
                    equality->type = {"bool", 0};
                    equality->line = arm.value->line;
                    equality->column = arm.value->column;
                    genBinary(equality);
                    text_ << "  test rax, rax\n  jnz " << armLabels[i] << "\n";
                }
                if (defaultArm >= 0) text_ << "  jmp " << armLabels[static_cast<size_t>(defaultArm)] << "\n";
                else text_ << "  jmp " << endLabel << "\n";
                for (size_t i = 0; i < s->compareArms.size(); ++i) {
                    text_ << armLabels[i] << ":\n";
                    activeScopeSymbols_.push_back(s->compareArms[i].scopeSymbols);
                    for (const auto& child : s->compareArms[i].body) genStmt(child);
                    emitClearSymbols(s->compareArms[i].scopeSymbols);
                    activeScopeSymbols_.pop_back();
                    text_ << "  jmp " << endLabel << "\n";
                }
                emitClearSymbols(s->scopeSymbols);
                activeScopeSymbols_.pop_back();
                text_ << endLabel << ":\n";
                break;
            }
        }
    }

    void emitArithmetic(const std::string& op, const Type& t) {
        if (t.base == "float64") {
            text_ << "  movq xmm0, rax\n  movq xmm1, rcx\n";
            if (op == "+") text_ << "  addsd xmm0, xmm1\n";
            else if (op == "-") text_ << "  subsd xmm0, xmm1\n";
            else if (op == "*") text_ << "  mulsd xmm0, xmm1\n";
            else if (op == "/") text_ << "  divsd xmm0, xmm1\n";
            text_ << "  movq rax, xmm0\n";
        } else {
            if (op == "+") text_ << "  add rax, rcx\n  jo __forx_arithmetic_panic\n";
            else if (op == "-") text_ << "  sub rax, rcx\n  jo __forx_arithmetic_panic\n";
            else if (op == "*") text_ << "  imul rax, rcx\n  jo __forx_arithmetic_panic\n";
            else if (op == "/" || op == "%") {
                text_ << "  test rcx, rcx\n  jz __forx_arithmetic_panic\n";
                text_ << "  movabs rdx, 0x8000000000000000\n  cmp rax, rdx\n  jne .Lforx_div_ok_" << nextCodeLabel_ << "\n";
                text_ << "  cmp rcx, -1\n  je __forx_arithmetic_panic\n.Lforx_div_ok_" << nextCodeLabel_++ << ":\n";
                text_ << "  cqo\n  idiv rcx\n";
                if (op == "%") text_ << "  mov rax, rdx\n";
            }
        }
    }

    int anyTag(const Type& t) const {
        if (t.base == "int") return 1;
        if (t.base == "float64") return 2;
        if (t.base == "bool") return 3;
        if (t.base == "string") return 4;
        if (t.base == "error") return 8;
        if (t.base == "Cont") return 9;
        if (t.array) return 7;
        if (t.pointers) return 5;
        return 6; // struct reference
    }

    void genAnyBox(const ExprPtr& e) {
        if (e->type.base == "any") { genExpr(e); return; }
        genExpr(e);
        emitPush("rax");
        text_ << "  mov rdi, " << anyTag(e->type) << "\n";
        emitPop("rsi");
        emitCall("__forx_any_box");
    }

    std::optional<int64_t> constantInteger(const ExprPtr& e) const {
        if (!e) return std::nullopt;
        switch (e->kind) {
            case Expr::IntLiteral:
            case Expr::ErrorCode:
                return e->intValue;
            case Expr::BoolLiteral:
                return e->boolValue ? int64_t{1} : int64_t{0};
            case Expr::Name:
                if (e->text == "null") return int64_t{0};
                return std::nullopt;
            case Expr::Unary: {
                const auto value = constantInteger(e->left);
                if (!value) return std::nullopt;
                if (e->text == "+") return value;
                if (e->text == "-" && *value != INT64_MIN) return -*value;
                return std::nullopt;
            }
            default:
                return std::nullopt;
        }
    }

    static bool fitsSignedImmediate32(int64_t value) {
        return value >= INT32_MIN && value <= INT32_MAX;
    }

    void genExpr(const ExprPtr& e) {
        if (e->implicitAddress) {
            genLValueAddress(e);
            return;
        }
        switch (e->kind) {
            case Expr::IntLiteral:
                text_ << "  mov rax, " << e->intValue << "\n";
                break;
            case Expr::FloatLiteral: {
                std::string label = floatLabel(e->floatValue);
                text_ << "  movsd xmm0, QWORD PTR [rip+" << label << "]\n  movq rax, xmm0\n";
                break;
            }
            case Expr::StringLiteral: {
                std::string label = stringLabel(e->text);
                text_ << "  lea rax, [rip+" << label << "]\n";
                break;
            }
            case Expr::BoolLiteral:
                text_ << "  mov rax, " << (e->boolValue ? 1 : 0) << "\n";
                break;
            case Expr::ErrorCode:
                text_ << "  mov rax, " << e->intValue << "\n";
                break;
            case Expr::Lambda:
                text_ << "  lea rax, [rip+" << functionLabel(e->resolvedName) << "]\n";
                break;
            case Expr::Name:
                if (e->text == "null") text_ << "  xor eax, eax\n";
                else if (!e->resolvedName.empty()) {
                    auto found = sema_.functions().find(e->resolvedName);
                    const std::string label = found != sema_.functions().end() && found->second->isExtern
#if defined(_WIN32)
                        ? "__forx_msvc_external_" + found->second->externalSymbol : functionLabel(e->resolvedName);
#else
                        ? found->second->externalSymbol : functionLabel(e->resolvedName);
#endif
                    text_ << "  lea rax, [rip+" << label << "]\n";
                } else text_ << "  mov rax, QWORD PTR [rbp-" << offsetOf(e->symbol) << "]\n";
                break;
            case Expr::Await:
                genAwait(e);
                break;
            case Expr::Unary:
                if (e->text == "&") {
                    if (e->dereferenceSyntax) {
                        genExpr(e->left);
                        text_ << "  test rax, rax\n  jz __forx_null_panic\n  mov rax, QWORD PTR [rax]\n";
                    } else if (e->left->kind == Expr::Name)
                        text_ << "  lea rax, [rbp-" << offsetOf(e->left->symbol) << "]\n";
                    else genLValueAddress(e->left);
                    break;
                }
                genExpr(e->left);
                if (e->text == "-") {
                    if (e->type.base == "float64") text_ << "  btc rax, 63\n";
                    else text_ << "  neg rax\n  jo __forx_arithmetic_panic\n";
                } else if (e->text == "!") {
                    text_ << "  test rax, rax\n  sete al\n  movzx rax, al\n";
                } else if (e->text == "*") {
                    text_ << "  test rax, rax\n  jz __forx_null_panic\n  mov rax, QWORD PTR [rax]\n";
                }
                break;
            case Expr::Binary:
                genBinary(e);
                break;
            case Expr::Call:
                genCall(e);
                break;
            case Expr::Member:
                genExpr(e->left);
                text_ << "  test rax, rax\n  jz __forx_null_panic\n";
                if (e->memberOffset) text_ << "  add rax, " << e->memberOffset << "\n";
                text_ << "  mov rax, QWORD PTR [rax]\n";
                break;
            case Expr::Index:
                genArrayElementAddress(e);
                text_ << "  mov rax, QWORD PTR [rax]\n";
                break;
        }
    }

    void genArrayElementAddress(const ExprPtr& e) {
        genExpr(e->left); emitPush("rax");
        genExpr(e->right); text_ << "  mov rsi, rax\n"; emitPop("rdi");
        text_ << "  test rdi, rdi\n  jz __forx_null_panic\n  test rsi, rsi\n  js __forx_bounds_panic\n";
        text_ << "  cmp rsi, QWORD PTR [rdi-8]\n  jae __forx_bounds_panic\n  lea rax, [rdi+rsi*8]\n";
    }

    void genLValueAddress(const ExprPtr& e) {
        if (e->kind == Expr::Name) {
            text_ << "  lea rax, [rbp-" << offsetOf(e->symbol) << "]\n";
            return;
        }
        if (e->kind == Expr::Index) { genArrayElementAddress(e); return; }
        if (e->kind == Expr::Member) {
            genExpr(e->left);
            text_ << "  test rax, rax\n  jz __forx_null_panic\n";
            if (e->memberOffset) text_ << "  add rax, " << e->memberOffset << "\n";
            return;
        }
        if (e->kind == Expr::Unary && (e->text == "*" || e->dereferenceSyntax)) {
            genExpr(e->left); text_ << "  test rax, rax\n  jz __forx_null_panic\n"; return;
        }
        throw std::runtime_error("unsupported lvalue reached code generation");
    }

    void genBinary(const ExprPtr& e) {
        const std::string& op = e->text;
        if (op == "&&" || op == "||") {
            std::string shortLabel = newLabel("logic_short");
            std::string endLabel = newLabel("logic_end");
            genExpr(e->left);
            text_ << "  test rax, rax\n";
            text_ << (op == "&&" ? "  jz " : "  jnz ") << shortLabel << "\n";
            genExpr(e->right);
            text_ << "  jmp " << endLabel << "\n" << shortLabel << ":\n";
            text_ << "  mov rax, " << (op == "&&" ? 0 : 1) << "\n" << endLabel << ":\n";
            return;
        }
        if (op == "+" && e->type.base == "string") {
            genExpr(e->left);
            emitPush("rax");
            genExpr(e->right);
            text_ << "  mov rsi, rax\n";
            emitPop("rdi");
            emitCall("__fg_concat");
            return;
        }
        const auto rhsConstant = constantInteger(e->right);
        if (rhsConstant && e->left->type.isNumeric() && e->left->type.base == "int" &&
            (op == "+" || op == "-" || op == "*")) {
            genExpr(e->left);
            if (fitsSignedImmediate32(*rhsConstant)) {
                if (op == "+")
                    text_ << "  add rax, " << *rhsConstant << "\n";
                else if (op == "-")
                    text_ << "  sub rax, " << *rhsConstant << "\n";
                else
                    text_ << "  imul rax, rax, " << *rhsConstant << "\n";
                text_ << "  jo __forx_arithmetic_panic\n";
            } else {
                text_ << "  movabs rcx, " << *rhsConstant << "\n";
                emitArithmetic(op, e->type);
            }
            return;
        }

        const Type leftType = e->left->type;
        const bool rawScalar = leftType.base == "int" || leftType.base == "bool" ||
            leftType.base == "error" || leftType.base == "null" || leftType.isPointer();
        if (rhsConstant && rawScalar &&
            (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=")) {
            genExpr(e->left);
            if (fitsSignedImmediate32(*rhsConstant)) {
                text_ << "  cmp rax, " << *rhsConstant << "\n";
            } else {
                text_ << "  movabs rcx, " << *rhsConstant << "\n  cmp rax, rcx\n";
            }
            emitCompareSet(op, true);
            return;
        }

        genExpr(e->left);
        emitPush("rax");
        genExpr(e->right);
        text_ << "  mov rcx, rax\n";
        emitPop("rax");
        if (op == "+" || op == "-" || op == "*" || op == "/" || op == "%") {
            emitArithmetic(op, e->type);
            return;
        }
        if (e->left->type.base == "float64") {
            text_ << "  movq xmm0, rax\n  movq xmm1, rcx\n  ucomisd xmm0, xmm1\n";
            emitCompareSet(op, false);
        } else if (e->left->type.base == "string") {
            std::string leftOk = newLabel("str_left_ok");
            std::string rightOk = newLabel("str_right_ok");
            std::string empty = stringLabel("");
            text_ << "  test rax, rax\n  jnz " << leftOk << "\n  lea rax, [rip+" << empty << "]\n" << leftOk << ":\n";
            text_ << "  test rcx, rcx\n  jnz " << rightOk << "\n  lea rcx, [rip+" << empty << "]\n" << rightOk << ":\n";
            text_ << "  mov rdi, rax\n  mov rsi, rcx\n";
            emitCall("strcmp@PLT");
            text_ << "  cmp eax, 0\n";
            emitCompareSet(op, true);
        } else {
            text_ << "  cmp rax, rcx\n";
            emitCompareSet(op, true);
        }
    }

    void emitCompareSet(const std::string& op, bool signedOrder) {
        std::string instruction;
        if (op == "==") instruction = "sete";
        else if (op == "!=") instruction = "setne";
        else if (op == "<") instruction = signedOrder ? "setl" : "setb";
        else if (op == "<=") instruction = signedOrder ? "setle" : "setbe";
        else if (op == ">") instruction = signedOrder ? "setg" : "seta";
        else if (op == ">=") instruction = signedOrder ? "setge" : "setae";
        text_ << "  " << instruction << " al\n  movzx rax, al\n";
    }

    void genCall(const ExprPtr& e) {
        const std::string& name = e->resolvedName;
        if (name == "sleep") { genExpr(e->args[0]); text_ << "  mov rdi, rax\n"; emitCall("sleep@PLT"); text_ << "  xor eax, eax\n"; return; }
        if (name == "sleepMs") { genExpr(e->args[0]); text_ << "  test rax, rax\n  js __forx_sleep_panic\n  imul rdi, rax, 1000\n"; emitCall("usleep@PLT"); text_ << "  xor eax, eax\n"; return; }
        if (name.rfind("string.", 0) == 0) { genStringCall(name, e); return; }
        if (name.rfind("str.", 0) == 0) {
            genExpr(e->args[0]);
            text_ << "  mov rdi, rax\n";
            emitCall(name == "str.splitAllChars" ? "forx_string_split_all_chars" : "forx_string_split");
            return;
        }
        if (name.rfind("container.", 0) == 0) { genContainerCall(name.substr(10), e); return; }
        if (name.rfind("std.", 0) == 0) { genStdCall(name.substr(4), e); return; }
        if (name.rfind("fs.", 0) == 0) { genFileCall(name, e); return; }
        if (name.rfind("array.", 0) == 0 || name.rfind("net.", 0) == 0 || name.rfind("http.", 0) == 0 || name.rfind("tls.", 0) == 0 || name.rfind("websocket.", 0) == 0) { genSystemCall(name, e); return; }
        const Function* targetFunction = nullptr;
        auto targetIt = sema_.functions().find(name);
        if (targetIt != sema_.functions().end()) targetFunction = targetIt->second.get();
        if (targetFunction && targetFunction->isAsync) {
            genAsyncCall(targetFunction, e);
            return;
        }
        if (targetFunction && targetFunction->isExtern) {
#if defined(_WIN32)
            // Native Windows C libraries use the Microsoft x64 ABI: the first
            // four arguments occupy positional registers and every call reserves
            // 32 bytes of shadow space. Forx-generated functions remain System V.
            for (const auto& arg : e->args) {
                genExpr(arg);
                emitPush("rax");
            }
            const size_t extraArgs = e->args.size() > 4 ? e->args.size() - 4 : 0;
            const int callFrame = static_cast<int>(32 + extraArgs * 8);
            const int pad = (16 - ((stackDepth_ + callFrame) % 16)) % 16;
            const int allocation = callFrame + pad;
            if (allocation) {
                text_ << "  sub rsp, " << allocation << "\n";
                stackDepth_ += allocation;
            }
            static const char* intRegs[] = {"rcx", "rdx", "r8", "r9"};
            for (size_t i = 0; i < e->args.size(); ++i) {
                const size_t sourceOffset = static_cast<size_t>(allocation) + (e->args.size() - 1 - i) * 8;
                text_ << "  mov rax, QWORD PTR [rsp+" << sourceOffset << "]\n";
                const bool isFloat = i < targetFunction->params.size() && targetFunction->params[i].type.base == "float64" &&
                                     !targetFunction->params[i].type.array && targetFunction->params[i].type.pointers == 0;
                if (i < 4) {
                    if (isFloat) text_ << "  movq xmm" << i << ", rax\n";
                    else text_ << "  mov " << intRegs[i] << ", rax\n";
                } else {
                    text_ << "  mov QWORD PTR [rsp+" << (32 + (i - 4) * 8) << "], rax\n";
                }
            }
            text_ << "  call __forx_msvc_external_" << targetFunction->externalSymbol << "\n";
            if (allocation) {
                text_ << "  add rsp, " << allocation << "\n";
                stackDepth_ -= allocation;
            }
            if (!e->args.empty()) {
                const int argumentBytes = static_cast<int>(e->args.size() * 8);
                text_ << "  add rsp, " << argumentBytes << "\n";
                stackDepth_ -= argumentBytes;
            }
#else
            // System V ABI: integer-like arguments go to rdi..r9 and float64 arguments to xmm0..xmm7.
            // Floats are held as bit patterns in rax, so they are moved with movq.
            static const char* intRegs[] = {"rdi", "rsi", "rdx", "rcx", "r8", "r9"};
            std::vector<std::string> destinations;
            size_t nextInt = 0, nextFloat = 0;
            for (size_t i = 0; i < e->args.size(); ++i) {
                genExpr(e->args[i]);
                emitPush("rax");
                const bool isFloat = i < targetFunction->params.size() && targetFunction->params[i].type.base == "float64" &&
                                     !targetFunction->params[i].type.array && targetFunction->params[i].type.pointers == 0;
                destinations.push_back(isFloat ? "xmm" + std::to_string(nextFloat++) : std::string(intRegs[nextInt++]));
            }
            for (int i = static_cast<int>(e->args.size()) - 1; i >= 0; --i) {
                emitPop("rax");
                if (destinations[i].rfind("xmm", 0) == 0) text_ << "  movq " << destinations[i] << ", rax\n";
                else text_ << "  mov " << destinations[i] << ", rax\n";
            }
            emitCall(targetFunction->externalSymbol);
#endif
            if (targetFunction->returnType.base == "float64") text_ << "  movq rax, xmm0\n";
            return;
        }
        for (size_t i = 0; i < e->args.size(); ++i) {
            const auto& arg = e->args[i];
            if (targetFunction && i < targetFunction->params.size() && targetFunction->params[i].type.base == "any" && arg->type.base != "any" && arg->type.base != "null") genAnyBox(arg);
            else genExpr(arg);
            emitPush("rax");
        }
        static const char* regs[] = {"rdi", "rsi", "rdx", "rcx", "r8", "r9"};
        for (int i = static_cast<int>(e->args.size()) - 1; i >= 0; --i) {
            if (i < 6) emitPop(regs[i]);
            else emitPop("rax");
        }
        if (targetFunction && targetFunction->isExtern) emitCall(targetFunction->externalSymbol);
        else emitCall(functionLabel(name));
    }

    void genAsyncCall(const Function* target, const ExprPtr& e) {
        const size_t slots = std::max<size_t>(1, e->args.size());
        const size_t bytes = slots * 8;
        text_ << "  sub rsp, " << bytes << "\n";
        stackDepth_ += static_cast<int>(bytes);
        for (size_t i = 0; i < e->args.size(); ++i) {
            if (target && i < target->params.size() && target->params[i].type.base == "any" &&
                e->args[i]->type.base != "any" && e->args[i]->type.base != "null")
                genAnyBox(e->args[i]);
            else
                genExpr(e->args[i]);
            text_ << "  mov QWORD PTR [rsp+" << (i * 8) << "], rax\n";
        }
        text_ << "  lea rdi, [rip+" << functionLabel(e->resolvedName) << "]\n";
        text_ << "  mov esi, " << e->args.size() << "\n  mov rdx, rsp\n";
        emitCall("forx_container_run");
        text_ << "  add rsp, " << bytes << "\n";
        stackDepth_ -= static_cast<int>(bytes);
        text_ << "  test rax, rax\n  jz __forx_alloc_panic\n";
    }

    void genAwait(const ExprPtr& e) {
        genExpr(e->left);
        text_ << "  test rax, rax\n  jz __forx_null_panic\n";
        emitPush("rax");
        text_ << "  mov rdi, QWORD PTR [rsp]\n";
        emitCall("forx_container_wait");
        text_ << "  test eax, eax\n  jnz __forx_null_panic\n";
        text_ << "  mov rdi, QWORD PTR [rsp]\n";
        emitCall("forx_container_result");
        emitPush("rax");
        text_ << "  mov rdi, QWORD PTR [rsp+8]\n";
        emitCall("forx_container_release");
        emitPop("rax");
        text_ << "  add rsp, 8\n";
        stackDepth_ -= 8;
        if (e->left && e->left->kind == Expr::Name && e->left->symbol >= 0) {
            text_ << "  mov QWORD PTR [rbp-" << offsetOf(e->left->symbol) << "], 0\n";
        }
        if (e->type.base == "void") text_ << "  xor eax, eax\n";
    }

    void genContainerCall(const std::string& method, const ExprPtr& e) {
        const int receiverOffset = offsetOf(e->symbol);
        if (method == "run") {
            const size_t slots = std::max<size_t>(1, e->args.size());
            const size_t bytes = slots * 8;
            text_ << "  sub rsp, " << bytes << "\n";
            stackDepth_ += static_cast<int>(bytes);
            const Function* target = sema_.containerTargetForSymbol(e->symbol);
            for (size_t i = 0; i < e->args.size(); ++i) {
                if (target && i < target->params.size() && target->params[i].type.base == "any" &&
                    e->args[i]->type.base != "any" && e->args[i]->type.base != "null") genAnyBox(e->args[i]);
                else genExpr(e->args[i]);
                text_ << "  mov QWORD PTR [rsp+" << (i * 8) << "], rax\n";
            }
            text_ << "  mov rdi, QWORD PTR [rbp-" << receiverOffset << "]\n";
            text_ << "  mov esi, " << e->args.size() << "\n  mov rdx, rsp\n";
            emitCall("forx_container_run");
            text_ << "  add rsp, " << bytes << "\n";
            stackDepth_ -= static_cast<int>(bytes);
            return;
        }
        text_ << "  mov rdi, QWORD PTR [rbp-" << receiverOffset << "]\n";
        if (method == "finish") {
            genExpr(e->args[0]);
            text_ << "  mov rsi, rax\n";
            emitCall("forx_container_finish");
        } else if (method == "wait") emitCall("forx_container_wait");
        else if (method == "isRunning") emitCall("forx_container_is_running");
        else if (method == "isFinished") emitCall("forx_container_is_finished");
        else if (method == "result") text_ << "  call forx_container_result\n";
        else if (method == "cancel") emitCall("forx_container_cancel");
        else if (method == "release") emitCall("forx_container_release");
        if (method == "isRunning" || method == "isFinished" || method == "cancel")
            text_ << "  test eax, eax\n  setne al\n  movzx rax, al\n";
        else if (method == "wait" || method == "finish" || method == "release")
            text_ << "  movsxd rax, eax\n";
    }

    void genFileCall(const std::string& name, const ExprPtr& e) {
        if (name == "fs.open") {
            // Forx order: fs.open(mode, path); runtime ABI: (path, mode).
            genExpr(e->args[0]); emitPush("rax"); genExpr(e->args[1]);
            text_ << "  mov rdi, rax\n";
            emitPop("rsi");
            emitCall("forx_fs_open");
            return;
        }
        const int off = offsetOf(e->symbol);
        text_ << "  mov rdi, QWORD PTR [rbp-" << off << "]\n";
        if (name == "fs.File.read") {
            if (e->args.empty()) text_ << "  xor esi, esi\n  xor edx, edx\n";
            else if (e->args.size() == 1) {
                genExpr(e->args[0]); text_ << "  mov rdx, rax\n  mov esi, 1\n";
            } else {
                genExpr(e->args[0]); emitPush("rax"); genExpr(e->args[1]);
                text_ << "  mov rdx, rax\n"; emitPop("rsi");
            }
            emitCall("forx_fs_read");
        } else if (name == "fs.File.write") {
            genExpr(e->args[0]); text_ << "  mov rsi, rax\n"; emitCall("forx_fs_write");
        } else if (name == "fs.File.close") {
            emitCall("forx_fs_close");
        } else if (name == "fs.File.isOpen") {
            emitCall("forx_fs_is_open");
        }
    }

    void genStringCall(const std::string& name, const ExprPtr& e) {
        std::string symbol;
        if (name == "string.length") symbol = "forx_string_length";
        else if (name == "string.contains") symbol = "forx_string_contains";
        else if (name == "string.startsWith") symbol = "forx_string_starts_with";
        else if (name == "string.endsWith") symbol = "forx_string_ends_with";
        else if (name == "string.toLower") symbol = "forx_string_to_lower";
        else if (name == "string.toUpper") symbol = "forx_string_to_upper";
        else if (name == "string.trim") symbol = "forx_string_trim";
        else if (name == "string.replace") symbol = "forx_string_replace";
        else if (name == "string.substring") symbol = "forx_string_substring";
        else if (name == "string.regex.match") symbol = "forx_string_regex_match";
        else if (name == "string.regex.search") symbol = "forx_string_regex_search";
        else if (name == "string.regex.replace") symbol = "forx_string_regex_replace";
        else throw CompileError("unknown string runtime function '" + name + "'", e->line, e->column);

        for (const auto& arg : e->args) { genExpr(arg); emitPush("rax"); }
        static const char* regs[] = {"rdi", "rsi", "rdx"};
        for (int i = static_cast<int>(e->args.size()) - 1; i >= 0; --i) emitPop(regs[i]);
        emitCall(symbol);
    }

    void genSystemCall(const std::string& name, const ExprPtr& e) {
        const std::string method = name.substr(name.find('.') + 1);
        if (name.rfind("array.", 0) == 0) {
            if (method == "len") {
                genExpr(e->args[0]); text_ << "  test rax, rax\n  jz __forx_null_panic\n  mov rax, QWORD PTR [rax-8]\n";
            } else if (method == "append") {
                genExpr(e->args[0]); emitPush("rax");
                if (e->args[0]->type.base == "any" && e->args[1]->type.base != "any") genAnyBox(e->args[1]); else genExpr(e->args[1]);
                text_ << "  mov rsi, rax\n"; emitPop("rdi"); emitCall("__forx_array_append");
            } else if (method.size() > 2 && method.substr(method.size() - 2) == "2D") {
                genExpr(e->args[0]); emitPush("rax"); genExpr(e->args[1]); text_ << "  mov rsi, rax\n"; emitPop("rdi"); emitCall("__forx_array_new2d");
            } else {
                genExpr(e->args[0]); text_ << "  mov rdi, rax\n"; emitCall("__forx_array_new");
            }
            return;
        }
        auto callRuntime = [&](const std::string& symbol, bool integerResult = true) {
            for (const auto& arg : e->args) { genExpr(arg); emitPush("rax"); }
            static const char* regs[] = {"rdi","rsi","rdx","rcx","r8","r9"};
            for (int i=static_cast<int>(e->args.size())-1;i>=0;--i) emitPop(regs[i]);
            emitCall(symbol); if(integerResult) text_ << "  movsxd rax, eax\n";
        };
        if (name.rfind("net.", 0) == 0) {
            if(method=="tcpSocket6"){text_<<"  xor edi, edi\n";emitCall("forx_net_socket6");text_<<"  movsxd rax, eax\n";return;}
            if(method=="udpSocket6"){text_<<"  mov edi, 1\n";emitCall("forx_net_socket6");text_<<"  movsxd rax, eax\n";return;}
            if(method=="connectHost"){callRuntime("forx_net_connect_host");return;}
            if(method=="udpConnectHost"){callRuntime("forx_net_udp_connect_host");return;}
            if(method=="bindHost"){callRuntime("forx_net_bind_host");return;}
            if(method=="sendTo"){callRuntime("forx_net_send_to");return;}
            if(method=="recvFrom"){callRuntime("forx_net_recv_from");return;}
            if(method=="sendAll"){callRuntime("forx_net_send_all");return;}
            if(method=="shutdown"){callRuntime("forx_net_shutdown");return;}
            if (method == "tcpSocket") { emitCall("__forx_net_socket"); text_ << "  movsxd rax, eax\n"; return; }
            if (method == "udpSocket") { emitCall("__forx_net_udp_socket"); text_ << "  movsxd rax, eax\n"; return; }
            if (method == "isIPv4") { genExpr(e->args[0]); text_ << "  mov rsi, rax\n  mov edi, 2\n  lea rdx, [rip+__forx_ipcheck_buffer]\n"; emitCall("inet_pton@PLT"); text_ << "  cmp eax, 1\n  sete al\n  movzx rax, al\n"; return; }
            for (const auto& arg : e->args) { genExpr(arg); emitPush("rax"); }
            static const char* regs[] = {"rdi", "rsi", "rdx"};
            for (int i = static_cast<int>(e->args.size()) - 1; i >= 0; --i) emitPop(regs[i]);
            if (method == "bind") { emitCall("__forx_net_bind"); text_ << "  movsxd rax, eax\n"; }
            else if (method == "connect") { emitCall("__forx_net_connect"); text_ << "  movsxd rax, eax\n"; }
            else if (method == "udpConnect") { emitCall("__forx_net_udp_connect"); text_ << "  movsxd rax, eax\n"; }
            else if (method == "setTimeout") { emitCall("__forx_net_timeout"); text_ << "  movsxd rax, eax\n"; }
            else if (method == "listen") { emitCall("listen@PLT"); text_ << "  movsxd rax, eax\n"; }
            else if (method == "accept") { text_ << "  xor esi, esi\n  xor edx, edx\n"; emitCall("accept@PLT"); text_ << "  movsxd rax, eax\n"; }
            else if (method == "recv") { text_ << "  xor ecx, ecx\n"; emitCall("recv@PLT"); }
            else if (method == "send") { text_ << "  mov ecx, 0x4000\n"; emitCall("send@PLT"); }
            else if (method == "close") { emitCall("close@PLT"); text_ << "  movsxd rax, eax\n"; }
            return;
        }
        if(name.rfind("tls.",0)==0){if(method=="client")callRuntime("forx_tls_client", false);else if(method=="server")callRuntime("forx_tls_server", false);else if(method=="read")callRuntime("forx_tls_read");else if(method=="write")callRuntime("forx_tls_write");else if(method=="close")callRuntime("forx_tls_close");return;}
        if(name.rfind("websocket.",0)==0){if(method=="accept")callRuntime("forx_ws_accept");else if(method=="connect")callRuntime("forx_ws_connect");else if(method=="read")callRuntime("forx_ws_read");else if(method=="write")callRuntime("forx_ws_write");else if(method=="writeClient")callRuntime("forx_ws_write_client");return;}
        if (name.rfind("http.", 0) == 0) {
            if(method=="read"){
                for(const auto&arg:e->args){genExpr(arg);emitPush("rax");}emitPop("rdx");emitPop("rsi");emitPop("rdi");text_<<"  xor ecx, ecx\n";emitCall("recv@PLT");
            } else if(method=="respond") callRuntime("forx_http_respond_full");
            else if(method=="parse") callRuntime("forx_http_parse", false);
            else if(method=="method") callRuntime("forx_http_method", false);
            else if(method=="path") callRuntime("forx_http_path", false);
            else if(method=="body") callRuntime("forx_http_body", false);
            else if(method=="header") callRuntime("forx_http_header", false);
            else if(method=="requestFree") callRuntime("forx_http_request_free");
            else if(method=="request") callRuntime("forx_http_send_request");
            else if(method=="routeAdd") callRuntime("forx_http_route_add");
            else if(method=="dispatch") callRuntime("forx_http_dispatch");
            else if(method=="useHeader") callRuntime("forx_http_use_header");
            return;
        }
    }

    void genStdCall(const std::string& method, const ExprPtr& e) {
        if (method == "print" || method == "printf" || method == "println" || method == "log") {
            const Type& t = e->args[0]->type;
            const int newline = (method == "println" || method == "log") ? 1 : 0;
#if defined(_WIN32)
            // Never forward a SysV va_list into the Microsoft/UCRT variadic ABI.
            // Use fixed-signature bridges for each supported output type instead.
            if (t.base == "any") {
                genExpr(e->args[0]);
                text_ << "  mov rdi, rax\n  mov esi, " << newline << "\n";
                emitCall("__forx_any_print");
                return;
            }
            genExpr(e->args[0]);
            if (t.base == "string") {
                text_ << "  mov rdi, rax\n  mov esi, " << newline << "\n";
                emitCall("forx_sysv_print_string");
            } else if (t.base == "float64") {
                text_ << "  movq xmm0, rax\n  mov edi, " << newline << "\n";
                emitCall("forx_sysv_print_f64");
            } else if (t.base == "bool") {
                text_ << "  mov rdi, rax\n  mov esi, " << newline << "\n";
                emitCall("forx_sysv_print_bool");
            } else if (t.base == "error") {
                text_ << "  mov rdi, rax\n  mov esi, " << newline << "\n";
                emitCall("forx_sysv_print_error");
            } else {
                text_ << "  mov rdi, rax\n  mov esi, " << newline << "\n";
                emitCall("forx_sysv_print_i64");
            }
#else
            if (t.base == "any") {
                genExpr(e->args[0]);
                text_ << "  mov rdi, rax\n  mov esi, " << newline << "\n";
                emitCall("__forx_any_print");
                return;
            }
            genExpr(e->args[0]);
            std::string fmt;
            if (t.base == "string") fmt = newline ? "%s\n" : "%s";
            else if (t.base == "float64") fmt = newline ? "%g\n" : "%g";
            else if (t.base == "bool") fmt = newline ? "%s\n" : "%s";
            else if (t.base == "error") fmt = newline ? "E%03ld\n" : "E%03ld";
            else fmt = newline ? "%ld\n" : "%ld";
            if (t.base == "bool") {
                std::string trueLabel = stringLabel("true");
                std::string falseLabel = stringLabel("false");
                std::string fmtLabel = stringLabel(fmt);
                text_ << "  test rax, rax\n  lea rsi, [rip+" << trueLabel << "]\n  lea rdx, [rip+" << falseLabel << "]\n  cmovz rsi, rdx\n";
                text_ << "  lea rdi, [rip+" << fmtLabel << "]\n  xor eax, eax\n";
            } else if (t.base == "float64") {
                std::string fmtLabel = stringLabel(fmt);
                text_ << "  movq xmm0, rax\n  lea rdi, [rip+" << fmtLabel << "]\n  mov eax, 1\n";
            } else {
                std::string fmtLabel = stringLabel(fmt);
                text_ << "  mov rsi, rax\n  lea rdi, [rip+" << fmtLabel << "]\n  xor eax, eax\n";
            }
            emitCall("printf@PLT");
#endif
        } else if (method == "breakline") {
#if defined(_WIN32)
            emitCall("forx_sysv_print_newline");
#else
            std::string fmtLabel = stringLabel("\n");
            text_ << "  lea rdi, [rip+" << fmtLabel << "]\n  xor eax, eax\n";
            emitCall("printf@PLT");
#endif
        } else if (method == "cursor" || method == "cursormax") {
            text_ << "  xor eax, eax\n";
        } else if (method == "setcursor") {
            for (const auto& arg : e->args) genExpr(arg);
            text_ << "  xor eax, eax\n";
        } else if (method == "scanint") {
            if (!e->args.empty()) { genExpr(e->args[0]); }
#if defined(_WIN32)
            text_ << "  lea rdi, [rip+__fg_scan_i64]\n";
            emitCall("forx_sysv_scan_i64");
#else
            std::string fmt = stringLabel("%ld");
            text_ << "  lea rdi, [rip+" << fmt << "]\n  lea rsi, [rip+__fg_scan_i64]\n  xor eax, eax\n";
            emitCall("scanf@PLT");
#endif
            text_ << "  mov rax, QWORD PTR [rip+__fg_scan_i64]\n";
        } else if (method == "scanfloat") {
            if (!e->args.empty()) genExpr(e->args[0]);
#if defined(_WIN32)
            text_ << "  lea rdi, [rip+__fg_scan_f64]\n";
            emitCall("forx_sysv_scan_f64");
#else
            std::string fmt = stringLabel("%lf");
            text_ << "  lea rdi, [rip+" << fmt << "]\n  lea rsi, [rip+__fg_scan_f64]\n  xor eax, eax\n";
            emitCall("scanf@PLT");
#endif
            text_ << "  mov rax, QWORD PTR [rip+__fg_scan_f64]\n";
        } else if (method == "scanstr" || method == "scanstring") {
            if (!e->args.empty()) genExpr(e->args[0]);
            emitCall("__fg_readline");
        }
    }

    static std::string runtimeAssembly() {
        return R"ASM(
.extern strcmp
.type __forx_alloc_panic, @function
__forx_alloc_panic:
  mov eax, 44
  cmp QWORD PTR fs:__forx_handler_top@tpoff, 0
  jne __forx_catch_trap
  mov eax, 1
  mov edi, 2
  lea rsi, [rip+.Lforx_alloc_message]
  mov edx, 9
  syscall
  mov eax, 60
  mov edi, 73
  syscall
  ud2
.type __forx_bounds_panic, @function
__forx_bounds_panic:
  mov eax, 42
  cmp QWORD PTR fs:__forx_handler_top@tpoff, 0
  jne __forx_catch_trap
  mov eax, 1
  mov edi, 2
  lea rsi, [rip+.Lforx_bounds_message]
  mov edx, 9
  syscall
  mov eax, 60
  mov edi, 72
  syscall
  ud2
.type __forx_sleep_panic, @function
__forx_sleep_panic:
  mov eax, 46
  cmp QWORD PTR fs:__forx_handler_top@tpoff, 0
  jne __forx_catch_trap
  mov eax, 1
  mov edi, 2
  lea rsi, [rip+.Lforx_sleep_message]
  mov edx, 9
  syscall
  mov eax, 60
  mov edi, 74
  syscall
  ud2
 .type __forx_any_box, @function
__forx_any_box:
  push rbp
  mov rbp, rsp
  sub rsp, 16
  mov QWORD PTR [rbp-8], rdi
  mov QWORD PTR [rbp-16], rsi
  mov edi, 16
  call forx_gc_alloc
  test rax, rax
  jz __forx_alloc_panic
  mov rcx, QWORD PTR [rbp-8]
  mov QWORD PTR [rax], rcx
  mov rcx, QWORD PTR [rbp-16]
  mov QWORD PTR [rax+8], rcx
  leave
  ret
.size __forx_any_box, .-__forx_any_box
.type __forx_any_print, @function
__forx_any_print:
  push rbp
  mov rbp, rsp
  sub rsp, 16
  mov QWORD PTR [rbp-8], rdi
  mov QWORD PTR [rbp-16], rsi
  test rdi, rdi
  jz .Lforx_any_null
  mov rax, QWORD PTR [rdi]
  mov rsi, QWORD PTR [rdi+8]
  cmp rax, 1
  je .Lforx_any_int
  cmp rax, 2
  je .Lforx_any_float
  cmp rax, 3
  je .Lforx_any_bool
  cmp rax, 4
  je .Lforx_any_string
  cmp rax, 8
  je .Lforx_any_error
  jmp .Lforx_any_pointer
.Lforx_any_int:
  cmp QWORD PTR [rbp-16], 0
  je .Lforx_any_int_plain
  lea rdi, [rip+.Lforx_any_int_nl]
  jmp .Lforx_any_printf_int
.Lforx_any_int_plain:
  lea rdi, [rip+.Lforx_any_int_fmt]
.Lforx_any_printf_int:
  xor eax, eax
  call printf@PLT
  jmp .Lforx_any_done
.Lforx_any_float:
  movq xmm0, rsi
  cmp QWORD PTR [rbp-16], 0
  je .Lforx_any_float_plain
  lea rdi, [rip+.Lforx_any_float_nl]
  jmp .Lforx_any_printf_float
.Lforx_any_float_plain:
  lea rdi, [rip+.Lforx_any_float_fmt]
.Lforx_any_printf_float:
  mov eax, 1
  call printf@PLT
  jmp .Lforx_any_done
.Lforx_any_bool:
  test rsi, rsi
  jz .Lforx_any_false
  lea rsi, [rip+.Lforx_any_true]
  jmp .Lforx_any_bool_fmt
.Lforx_any_false:
  lea rsi, [rip+.Lforx_any_false_text]
.Lforx_any_bool_fmt:
  cmp QWORD PTR [rbp-16], 0
  je .Lforx_any_bool_plain
  lea rdi, [rip+.Lforx_any_string_nl]
  jmp .Lforx_any_printf_string
.Lforx_any_bool_plain:
  lea rdi, [rip+.Lforx_any_string_fmt]
.Lforx_any_printf_string:
  xor eax, eax
  call printf@PLT
  jmp .Lforx_any_done
.Lforx_any_string:
  test rsi, rsi
  jnz .Lforx_any_string_ready
  lea rsi, [rip+.Lforx_any_null_text]
.Lforx_any_string_ready:
  cmp QWORD PTR [rbp-16], 0
  je .Lforx_any_string_plain
  lea rdi, [rip+.Lforx_any_string_nl]
  jmp .Lforx_any_printf_string
.Lforx_any_string_plain:
  lea rdi, [rip+.Lforx_any_string_fmt]
  jmp .Lforx_any_printf_string
.Lforx_any_error:
  cmp QWORD PTR [rbp-16], 0
  je .Lforx_any_error_plain
  lea rdi, [rip+.Lforx_any_error_nl]
  jmp .Lforx_any_printf_int
.Lforx_any_error_plain:
  lea rdi, [rip+.Lforx_any_error_fmt]
  jmp .Lforx_any_printf_int
.Lforx_any_pointer:
  cmp QWORD PTR [rbp-16], 0
  je .Lforx_any_pointer_plain
  lea rdi, [rip+.Lforx_any_pointer_nl]
  jmp .Lforx_any_printf_int
.Lforx_any_pointer_plain:
  lea rdi, [rip+.Lforx_any_pointer_fmt]
  jmp .Lforx_any_printf_int
.Lforx_any_null:
  lea rsi, [rip+.Lforx_any_null_text]
  cmp QWORD PTR [rbp-16], 0
  je .Lforx_any_null_plain
  lea rdi, [rip+.Lforx_any_string_nl]
  jmp .Lforx_any_printf_string
.Lforx_any_null_plain:
  lea rdi, [rip+.Lforx_any_string_fmt]
  jmp .Lforx_any_printf_string
.Lforx_any_done:
  xor eax, eax
  leave
  ret
.size __forx_any_print, .-__forx_any_print
.type __forx_array_new2d, @function
__forx_array_new2d:
  push rbp
  mov rbp, rsp
  push rbx
  push r12
  push r13
  push r14
  mov r12, rdi
  mov r13, rsi
  mov rdi, r12
  call __forx_array_new
  mov rbx, rax
  xor r14d, r14d
.Lforx_array_new2d_loop:
  cmp r14, r12
  jae .Lforx_array_new2d_done
  mov rdi, r13
  call __forx_array_new
  mov QWORD PTR [rbx+r14*8], rax
  inc r14
  jmp .Lforx_array_new2d_loop
.Lforx_array_new2d_done:
  mov rax, rbx
  pop r14
  pop r13
  pop r12
  pop rbx
  leave
  ret
.size __forx_array_new2d, .-__forx_array_new2d
.type __forx_array_new, @function
__forx_array_new:
  push rbp
  mov rbp, rsp
  sub rsp, 16
  test rdi, rdi
  js __forx_alloc_panic
  mov QWORD PTR [rbp-8], rdi
  mov rax, 0x0fffffffffffffff
  cmp rdi, rax
  ja __forx_alloc_panic
  lea rsi, [rdi*8+8]
  mov edi, 1
  mov rdi, 1
  mov rsi, rsi
  call forx_gc_calloc
  test rax, rax
  jz __forx_alloc_panic
  mov rcx, QWORD PTR [rbp-8]
  mov QWORD PTR [rax], rcx
  add rax, 8
  leave
  ret
.size __forx_array_new, .-__forx_array_new
.type __forx_array_append, @function
__forx_array_append:
  push rbp
  mov rbp, rsp
  sub rsp, 16
  test rdi, rdi
  jz __forx_null_panic
  mov QWORD PTR [rbp-8], rsi
  lea rdi, [rdi-8]
  mov rax, QWORD PTR [rdi]
  mov QWORD PTR [rbp-16], rdi
  mov rcx, 0x0ffffffffffffffe
  cmp rax, rcx
  ja __forx_alloc_panic
  lea rsi, [rax*8+16]
  mov rdi, QWORD PTR [rbp-16]
  call forx_gc_realloc
  test rax, rax
  jz __forx_alloc_panic
  mov rcx, QWORD PTR [rax]
  lea rdx, [rcx+1]
  mov QWORD PTR [rax], rdx
  mov r8, QWORD PTR [rbp-8]
  mov QWORD PTR [rax+rcx*8+8], r8
  add rax, 8
  leave
  ret
.size __forx_array_append, .-__forx_array_append
.type __forx_net_socket, @function
__forx_net_socket:
  mov edi, 2
  mov esi, 1
  xor edx, edx
  jmp socket@PLT
.size __forx_net_socket, .-__forx_net_socket
.type __forx_net_udp_socket, @function
__forx_net_udp_socket:
  mov edi, 2
  mov esi, 2
  xor edx, edx
  jmp socket@PLT
.size __forx_net_udp_socket, .-__forx_net_udp_socket

.type __forx_net_timeout, @function
__forx_net_timeout:
  push rbp
  mov rbp, rsp
  push rbx
  sub rsp, 24
  mov ebx, edi
  test esi, esi
  js .Lforx_timeout_fail
  mov eax, esi
  xor edx, edx
  mov ecx, 1000
  div ecx
  mov QWORD PTR [rbp-32], rax
  imul edx, edx, 1000
  mov QWORD PTR [rbp-24], rdx
  mov edi, ebx
  mov esi, 1
  mov edx, 20
  lea rcx, [rbp-32]
  mov r8d, 16
  call setsockopt@PLT
  test eax, eax
  js .Lforx_timeout_fail
  mov edi, ebx
  mov esi, 1
  mov edx, 21
  lea rcx, [rbp-32]
  mov r8d, 16
  call setsockopt@PLT
  jmp .Lforx_timeout_done
.Lforx_timeout_fail:
  mov eax, -1
.Lforx_timeout_done:
  add rsp, 24
  pop rbx
  leave
  ret
.size __forx_net_timeout, .-__forx_net_timeout
.type __forx_net_bind, @function
__forx_net_bind:
  push rbp
  mov rbp, rsp
  push rbx
  push r12
  push r13
  sub rsp, 24
  mov ebx, edi
  mov r12, rsi
  mov r13d, edx
  mov QWORD PTR [rbp-40], 0
  mov QWORD PTR [rbp-32], 0
  mov WORD PTR [rbp-40], 2
  mov edi, r13d
  call htons@PLT
  mov WORD PTR [rbp-38], ax
  mov edi, 2
  mov rsi, r12
  lea rdx, [rbp-36]
  call inet_pton@PLT
  cmp eax, 1
  jne .Lforx_bind_fail
  mov edi, ebx
  lea rsi, [rbp-40]
  mov edx, 16
  call bind@PLT
  jmp .Lforx_bind_done
.Lforx_bind_fail:
  mov eax, -1
.Lforx_bind_done:
  add rsp, 24
  pop r13
  pop r12
  pop rbx
  leave
  ret
.size __forx_net_bind, .-__forx_net_bind
.type __forx_net_connect, @function
__forx_net_connect:
  push rbp
  mov rbp, rsp
  push rbx
  push r12
  push r13
  sub rsp, 24
  mov r12, rdi
  mov r13d, esi
  mov edi, 2
  mov esi, 1
  xor edx, edx
  call socket@PLT
  test eax, eax
  js .Lforx_connect_fail
  mov ebx, eax
  mov QWORD PTR [rbp-40], 0
  mov QWORD PTR [rbp-32], 0
  mov WORD PTR [rbp-40], 2
  mov edi, r13d
  call htons@PLT
  mov WORD PTR [rbp-38], ax
  mov edi, 2
  mov rsi, r12
  lea rdx, [rbp-36]
  call inet_pton@PLT
  cmp eax, 1
  jne .Lforx_connect_close_fail
  mov edi, ebx
  lea rsi, [rbp-40]
  mov edx, 16
  call connect@PLT
  test eax, eax
  js .Lforx_connect_close_fail
  mov eax, ebx
  jmp .Lforx_connect_done
.Lforx_connect_close_fail:
  mov edi, ebx
  call close@PLT
.Lforx_connect_fail:
  mov eax, -1
.Lforx_connect_done:
  add rsp, 24
  pop r13
  pop r12
  pop rbx
  leave
  ret
.size __forx_net_connect, .-__forx_net_connect
.type __forx_net_udp_connect, @function
__forx_net_udp_connect:
  push rbp
  mov rbp, rsp
  push rbx
  push r12
  push r13
  sub rsp, 24
  mov r12, rdi
  mov r13d, esi
  mov edi, 2
  mov esi, 2
  xor edx, edx
  call socket@PLT
  test eax, eax
  js .Lforx_connect_fail_udp
  mov ebx, eax
  mov QWORD PTR [rbp-40], 0
  mov QWORD PTR [rbp-32], 0
  mov WORD PTR [rbp-40], 2
  mov edi, r13d
  call htons@PLT
  mov WORD PTR [rbp-38], ax
  mov edi, 2
  mov rsi, r12
  lea rdx, [rbp-36]
  call inet_pton@PLT
  cmp eax, 1
  jne .Lforx_connect_close_fail_udp
  mov edi, ebx
  lea rsi, [rbp-40]
  mov edx, 16
  call connect@PLT
  test eax, eax
  js .Lforx_connect_close_fail_udp
  mov eax, ebx
  jmp .Lforx_connect_done_udp
.Lforx_connect_close_fail_udp:
  mov edi, ebx
  call close@PLT
.Lforx_connect_fail_udp:
  mov eax, -1
.Lforx_connect_done_udp:
  add rsp, 24
  pop r13
  pop r12
  pop rbx
  leave
  ret
.size __forx_net_udp_connect, .-__forx_net_udp_connect
.type __forx_http_respond, @function
__forx_http_respond:
  push rbp
  mov rbp, rsp
  push rbx
  push r12
  push r13
  push r14
  sub rsp, 16
  mov r12d, edi
  mov r13, rsi
  mov r14, rdx
  mov rdi, r14
  call strlen@PLT
  mov rbx, rax
  lea rdi, [rbx+256]
  call malloc@PLT
  test rax, rax
  jz __forx_alloc_panic
  mov QWORD PTR [rbp-40], rax
  mov rdi, rax
  lea rsi, [rbx+256]
  lea rdx, [rip+.Lforx_http_fmt]
  mov rcx, r13
  mov r8, rbx
  mov r9, r14
  xor eax, eax
  call snprintf@PLT
  test eax, eax
  js .Lforx_http_fail
  mov DWORD PTR [rbp-44], eax
  mov edi, r12d
  mov rsi, QWORD PTR [rbp-40]
  mov edx, DWORD PTR [rbp-44]
  mov ecx, 0x4000
  call send@PLT
  movsxd rbx, eax
  mov rdi, QWORD PTR [rbp-40]
  call free@PLT
  mov rax, rbx
  jmp .Lforx_http_done
.Lforx_http_fail:
  mov rdi, QWORD PTR [rbp-40]
  call free@PLT
  mov eax, -1
.Lforx_http_done:
  add rsp, 16
  pop r14
  pop r13
  pop r12
  pop rbx
  leave
  ret
.size __forx_http_respond, .-__forx_http_respond
.type __forx_null_panic, @function
__forx_null_panic:
  mov eax, 43
  cmp QWORD PTR fs:__forx_handler_top@tpoff, 0
  jne __forx_catch_trap
  mov eax, 1
  mov edi, 2
  lea rsi, [rip+.Lforx_null_message]
  mov edx, 9
  syscall
  mov eax, 60
  mov edi, 71
  syscall
  ud2

.type __forx_arithmetic_panic, @function
__forx_arithmetic_panic:
  mov eax, 45
  cmp QWORD PTR fs:__forx_handler_top@tpoff, 0
  jne __forx_catch_trap
  mov eax, 1
  mov edi, 2
  lea rsi, [rip+.Lforx_arithmetic_message]
  mov edx, 46
  syscall
  mov eax, 60
  mov edi, 70
  syscall
  ud2

.type __forx_catch_trap, @function
__forx_catch_trap:
  mov r11, QWORD PTR fs:__forx_handler_top@tpoff
  mov rdx, QWORD PTR [r11]
  mov QWORD PTR fs:__forx_handler_top@tpoff, rdx
  mov rdx, QWORD PTR [r11-32]
  mov QWORD PTR [rdx], rax
  mov rdx, QWORD PTR [r11-8]
  mov rsp, QWORD PTR [r11-16]
  mov rbp, rdx
  mov r9, QWORD PTR [r11-40]
  sub rsp, 16
  mov QWORD PTR [rsp], r11
  mov rdi, r9
  call forx_defer_run
  mov r11, QWORD PTR [rsp]
  add rsp, 16
  mov r10, QWORD PTR [r11-24]
  jmp r10

.extern strcmp
.type __fg_concat, @function
__fg_concat:
  push rbp
  mov rbp, rsp
  push rbx
  push r12
  push r13
  push r14
  sub rsp, 32
  mov rbx, rdi
  mov r12, rsi
  test rbx, rbx
  jnz .Lfg_concat_left_ok
  lea rbx, [rip+.Lfg_empty]
.Lfg_concat_left_ok:
  test r12, r12
  jnz .Lfg_concat_right_ok
  lea r12, [rip+.Lfg_empty]
.Lfg_concat_right_ok:
  mov rdi, rbx
  call strlen@PLT
  mov QWORD PTR [rbp-40], rax
  mov rdi, r12
  call strlen@PLT
  mov QWORD PTR [rbp-48], rax
  mov rdi, QWORD PTR [rbp-40]
  add rdi, QWORD PTR [rbp-48]
  jc __forx_alloc_panic
  add rdi, 1
  jc __forx_alloc_panic
  call forx_gc_alloc
  test rax, rax
  jz __forx_alloc_panic
  mov r13, rax
  mov rdi, r13
  mov rsi, rbx
  call strcpy@PLT
  mov rdi, r13
  mov rsi, r12
  call strcat@PLT
  mov rax, r13
  add rsp, 32
  pop r14
  pop r13
  pop r12
  pop rbx
  leave
  ret
.size __fg_concat, .-__fg_concat

.section .rodata
.Lfg_empty: .string ""
.align 8
.Lforx_rand_max: .double 2147483647.0
.Lforx_any_int_fmt: .string "%ld"
.Lforx_any_int_nl: .string "%ld\n"
.Lforx_any_float_fmt: .string "%g"
.Lforx_any_float_nl: .string "%g\n"
.Lforx_any_string_fmt: .string "%s"
.Lforx_any_string_nl: .string "%s\n"
.Lforx_any_error_fmt: .string "E%03ld"
.Lforx_any_error_nl: .string "E%03ld\n"
.Lforx_any_pointer_fmt: .string "0x%lx"
.Lforx_any_pointer_nl: .string "0x%lx\n"
.Lforx_any_true: .string "true"
.Lforx_any_false_text: .string "false"
.Lforx_any_null_text: .string "null"
.Lforx_arithmetic_message: .ascii "0:0 E045\n"
.Lforx_null_message: .ascii "0:0 E043\n"
.Lforx_alloc_message: .ascii "0:0 E044\n"
.Lforx_bounds_message: .ascii "0:0 E042\n"
.Lforx_sleep_message: .ascii "0:0 E046\n"
.Lforx_http_fmt: .string "HTTP/1.1 %ld Status\r\nContent-Length: %ld\r\nContent-Type: text/plain; charset=utf-8\r\nConnection: close\r\n\r\n%s"
.text
.type __fg_readline, @function
__fg_readline:
  push rbp
  mov rbp, rsp
  sub rsp, 16
  lea rdi, [rip+__fg_inputbuf]
  mov esi, 4096
  mov rdx, QWORD PTR [rip+stdin]
  call fgets@PLT
  test rax, rax
  je .Lfg_readline_empty
  lea rdi, [rip+__fg_inputbuf]
  call strlen@PLT
  test rax, rax
  je .Lfg_readline_done
  lea rcx, [rip+__fg_inputbuf]
  dec rax
  cmp BYTE PTR [rcx+rax], 10
  jne .Lfg_readline_done
  mov BYTE PTR [rcx+rax], 0
  jmp .Lfg_readline_done
.Lfg_readline_empty:
  mov BYTE PTR [rip+__fg_inputbuf], 0
.Lfg_readline_done:
  lea rax, [rip+__fg_inputbuf]
  leave
  ret
.size __fg_readline, .-__fg_readline
)ASM";
    }
};

class Optimizer {
public:
    void run(LoadedProject& project) {
        for (const auto& program : project.ordered) {
            for (const auto& fn : program->functions) optimizeList(fn->body);
        }
        optimizeList(project.root->statements);
    }

private:
    static bool isInt(const ExprPtr& e) { return e && e->kind == Expr::IntLiteral; }
    static bool isFloat(const ExprPtr& e) { return e && e->kind == Expr::FloatLiteral; }
    static bool isBool(const ExprPtr& e) { return e && e->kind == Expr::BoolLiteral; }
    static bool isString(const ExprPtr& e) { return e && e->kind == Expr::StringLiteral; }
    static void setInt(const ExprPtr& e, int64_t value) { e->kind = Expr::IntLiteral; e->type={"int",0}; e->intValue = value; e->text.clear(); e->left.reset(); e->right.reset(); e->args.clear(); }
    static void setBool(const ExprPtr& e, bool value) { e->kind = Expr::BoolLiteral; e->type={"bool",0}; e->boolValue = value; e->text.clear(); e->left.reset(); e->right.reset(); e->args.clear(); }
    static void setFloat(const ExprPtr& e, double value) { e->kind = Expr::FloatLiteral; e->type={"float64",0}; e->floatValue = value; e->text.clear(); e->left.reset(); e->right.reset(); e->args.clear(); }
    static void setString(const ExprPtr& e, std::string value) { e->kind = Expr::StringLiteral; e->type={"string",0}; e->text = std::move(value); e->left.reset(); e->right.reset(); e->args.clear(); }

    void fold(const ExprPtr& e) {
        if (!e) return;
        fold(e->left); fold(e->right);
        for (const auto& arg : e->args) fold(arg);
        if (e->kind == Expr::Unary) {
            if (e->text == "!" && isBool(e->left)) { setBool(e, !e->left->boolValue); return; }
            if (e->text == "-" && isInt(e->left) && e->left->intValue != INT64_MIN) { setInt(e, -e->left->intValue); return; }
            if (e->text == "+" && isInt(e->left)) { setInt(e, e->left->intValue); return; }
            if (e->text == "-" && isFloat(e->left)) { setFloat(e, -e->left->floatValue); return; }
            if (e->text == "+" && isFloat(e->left)) { setFloat(e, e->left->floatValue); return; }
        }
        if (e->kind != Expr::Binary || !e->left || !e->right) return;
        const std::string& op = e->text;
        if ((op == "&&" || op == "||") && isBool(e->left)) {
            if ((op == "&&" && !e->left->boolValue) || (op == "||" && e->left->boolValue)) { setBool(e, e->left->boolValue); return; }
            if (isBool(e->right)) { setBool(e, op == "&&" ? (e->left->boolValue && e->right->boolValue) : (e->left->boolValue || e->right->boolValue)); return; }
        }
        if (op == "." && isString(e->left) && isString(e->right)) { setString(e, e->left->text + e->right->text); return; }
        if (isInt(e->left) && isInt(e->right)) {
            const int64_t a=e->left->intValue, b=e->right->intValue;
            if ((op=="+"||op=="-"||op=="*") ) {
                int64_t v = 0;
                bool overflow = op=="+" ? __builtin_add_overflow(a,b,&v) : op=="-" ? __builtin_sub_overflow(a,b,&v) : __builtin_mul_overflow(a,b,&v);
                if (!overflow) { setInt(e, v); return; }
            } else if ((op=="/"||op=="%") && b!=0 && !(a==INT64_MIN && b==-1)) {
                setInt(e, op=="/" ? a/b : a%b); return;
            } else if (op=="=="||op=="!="||op=="<"||op=="<="||op==">"||op==">=") {
                bool v = op=="==" ? a==b : op=="!=" ? a!=b : op=="<" ? a<b : op=="<=" ? a<=b : op==">" ? a>b : a>=b;
                setBool(e,v); return;
            }
        }
        if (isFloat(e->left) && isFloat(e->right)) {
            const double a=e->left->floatValue,b=e->right->floatValue;
            if (op=="+"||op=="-"||op=="*"||(op=="/"&&b!=0.0)) { setFloat(e,op=="+"?a+b:op=="-"?a-b:op=="*"?a*b:a/b); return; }
            if (op=="=="||op=="!="||op=="<"||op=="<="||op==">"||op==">=") {
                setBool(e,op=="=="?a==b:op=="!="?a!=b:op=="<"?a<b:op=="<="?a<=b:op==">"?a>b:a>=b); return;
            }
        }
        if (isBool(e->left) && isBool(e->right) && (op=="=="||op=="!="))
            setBool(e, (op=="==") == (e->left->boolValue==e->right->boolValue));
        if (isString(e->left) && isString(e->right) && (op=="=="||op=="!="||op=="<"||op=="<="||op==">"||op==">=")) {
            const auto& a=e->left->text; const auto& b=e->right->text;
            setBool(e,op=="=="?a==b:op=="!="?a!=b:op=="<"?a<b:op=="<="?a<=b:op==">"?a>b:a>=b);
        }
    }

    void optimizeList(std::vector<StmtPtr>& list) {
        std::vector<StmtPtr> out;
        out.reserve(list.size());
        bool terminated = false;
        for (auto& s : list) {
            if (terminated) break;
            optimizeStmt(s);
            if (s->kind == Stmt::While && isBool(s->expr) && !s->expr->boolValue) continue;
            if (s->kind == Stmt::If && isBool(s->expr)) {
                auto block = std::make_shared<Stmt>(); block->kind = Stmt::Block; block->line=s->line; block->column=s->column;
                block->body = s->expr->boolValue ? std::move(s->body) : std::move(s->elseBody);
                optimizeList(block->body); out.push_back(std::move(block));
            } else {
                out.push_back(std::move(s));
                if (out.back()->kind == Stmt::Return || out.back()->kind == Stmt::Break ||
                    out.back()->kind == Stmt::Continue) terminated = true;
            }
        }
        list = std::move(out);
    }
    void optimizeStmt(const StmtPtr& s) {
        fold(s->expr); fold(s->expr2);
        if (s->init) optimizeStmt(s->init);
        if (s->step) optimizeStmt(s->step);
        optimizeList(s->body); optimizeList(s->elseBody);
        for (auto& arm : s->compareArms) {
            fold(arm.value);
            optimizeList(arm.body);
        }
    }
};

static std::string optimizeAssembly(std::string assembly) {
    std::istringstream in(assembly); std::ostringstream out; std::string line;
    std::vector<std::string> lines;
    while (std::getline(in, line)) lines.push_back(line);
    auto trim = [](std::string x) {
        const auto first = x.find_first_not_of(" \t");
        if (first == std::string::npos) return std::string{};
        const auto last = x.find_last_not_of(" \t");
        return x.substr(first, last - first + 1);
    };
    static const std::unordered_map<std::string, std::string> inverseBranches = {
        {"setl", "jge"}, {"setle", "jg"}, {"setg", "jle"}, {"setge", "jl"},
        {"sete", "jne"}, {"setne", "je"}, {"setb", "jae"}, {"setbe", "ja"},
        {"seta", "jbe"}, {"setae", "jb"}
    };
    static const std::unordered_map<std::string, std::string> directBranches = {
        {"setl", "jl"}, {"setle", "jle"}, {"setg", "jg"}, {"setge", "jge"},
        {"sete", "je"}, {"setne", "jne"}, {"setb", "jb"}, {"setbe", "jbe"},
        {"seta", "ja"}, {"setae", "jae"}
    };
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string t = trim(lines[i]);
        if (i + 4 < lines.size() && t.rfind("cmp rax,", 0) == 0) {
            const std::string setLine = trim(lines[i + 1]);
            const auto split = setLine.find(' ');
            const std::string setOp = split == std::string::npos ? "" : setLine.substr(0, split);
            const std::string branchLine = trim(lines[i + 4]);
            const bool branchOnFalse = branchLine.rfind("jz ", 0) == 0;
            const bool branchOnTrue = branchLine.rfind("jnz ", 0) == 0;
            const auto& branchMap = branchOnFalse ? inverseBranches : directBranches;
            const auto branch = branchMap.find(setOp);
            if ((branchOnFalse || branchOnTrue) && branch != branchMap.end() &&
                trim(lines[i + 2]) == "movzx rax, al" &&
                trim(lines[i + 3]) == "test rax, rax") {
                const std::string label = branchLine.substr(branchOnFalse ? 3 : 4);
                out << lines[i] << '\n';
                const auto indent = lines[i + 4].find_first_not_of(" \t");
                out << (indent == std::string::npos ? "" : lines[i + 4].substr(0, indent))
                    << branch->second << " " << label << '\n';
                i += 4;
                continue;
            }
        }
        if (t.rfind("mov ",0)==0) {
            auto comma=t.find(',');
            if(comma!=std::string::npos) {
                std::string a=t.substr(4,comma-4), b=t.substr(comma+1);
                a = trim(a); b = trim(b); if(a==b) continue;
            }
        }
        if (t.rfind("push ", 0) == 0 && i + 1 < lines.size()) {
            const std::string reg = t.substr(5);
            if (trim(lines[i + 1]) == "pop " + reg) { ++i; continue; }
        }
        if (t=="add rax, 0" || t=="sub rax, 0" || t=="add rcx, 0" || t=="sub rcx, 0") continue;
        if (t=="or rax, 0" || t=="or rcx, 0" || t=="and rax, -1" || t=="and rcx, -1") continue;
        out << lines[i] << '\n';
    }
    return out.str();
}

static int runProcess(const std::vector<std::string>& args) {
    if (args.empty()) return 127;
#if defined(_WIN32)
    std::vector<const char*> argv;
    argv.reserve(args.size() + 1);
    for (const auto& arg : args) argv.push_back(arg.c_str());
    argv.push_back(nullptr);
    const intptr_t status = _spawnvp(_P_WAIT, args[0].c_str(), argv.data());
    if (status == -1)
        throw std::runtime_error("forx: could not execute '" + args[0] + "': " + std::string(std::strerror(errno)));
    return static_cast<int>(status);
#else
    pid_t pid = fork();
    if (pid < 0) throw std::runtime_error("fork failed: " + std::string(std::strerror(errno)));
    if (pid == 0) {
        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        std::cerr << "forx: could not execute '" << args[0] << "': " << std::strerror(errno) << "\n";
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) throw std::runtime_error("waitpid failed: " + std::string(std::strerror(errno)));
    }
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 1;
#endif
}

static long currentProcessId() {
#if defined(_WIN32)
    return static_cast<long>(_getpid());
#else
    return static_cast<long>(getpid());
#endif
}

// Resolve the actual executable independently of argv[0]. When a user invokes
// `forx` through PATH, argv[0] can be just "forx", which is not a path relative
// to the current working directory. /proc/self/exe is authoritative on Linux.
static fs::path currentExecutablePath(const char* argv0) {
#if defined(_WIN32)
    char modulePath[32768];
    const DWORD length = GetModuleFileNameA(nullptr, modulePath, static_cast<DWORD>(sizeof(modulePath)));
    if (length > 0 && length < sizeof(modulePath)) return fs::path(std::string(modulePath, length));
#endif
#if defined(__linux__)
    char procPath[4096];
    const ssize_t length = ::readlink("/proc/self/exe", procPath, sizeof(procPath) - 1);
    if (length > 0 && static_cast<size_t>(length) < sizeof(procPath)) {
        procPath[length] = '\0';
        return fs::path(procPath);
    }
#endif
    fs::path argument = argv0 ? fs::path(argv0) : fs::path();
    std::error_code ec;
    if (argument.has_parent_path()) {
        fs::path resolved = fs::canonical(argument, ec);
        if (!ec) return resolved;
    } else if (argv0 && *argv0) {
        const char* pathValue = std::getenv("PATH");
        if (pathValue) {
            std::stringstream paths(pathValue);
            std::string entry;
#if defined(_WIN32)
            while (std::getline(paths, entry, ';')) {
#else
            while (std::getline(paths, entry, ':')) {
#endif
                fs::path candidate = (entry.empty() ? fs::path(".") : fs::path(entry)) / argument;
                ec.clear();
                if (fs::is_regular_file(candidate, ec) && !ec
#if defined(_WIN32)
                    && ::_access(candidate.string().c_str(), 0) == 0
#else
                    && ::access(candidate.c_str(), X_OK) == 0
#endif
                ) {
                    fs::path resolved = fs::canonical(candidate, ec);
                    if (!ec) return resolved;
                }
            }
        }
    }
    ec.clear();
    fs::path absolute = fs::absolute(argument, ec);
    return ec ? argument : absolute;
}

static fs::path findRuntimeDirectory(const fs::path& executableDirectory) {
    std::vector<fs::path> candidates;
    if (const char* overrideDirectory = std::getenv("FORX_RUNTIME_DIR")) {
        if (*overrideDirectory) candidates.emplace_back(overrideDirectory);
    }
    candidates.push_back(executableDirectory);
    candidates.push_back(executableDirectory.parent_path() / "lib" / "forx");
    candidates.push_back(executableDirectory.parent_path() / "lib");
    for (const auto& candidate : candidates) {
        std::error_code ec;
        if (fs::is_directory(candidate, ec) && !ec &&
            (fs::exists(candidate / "libforx_gc_runtime.a") ||
             fs::exists(candidate / "libforx_fs_runtime.a") ||
             fs::exists(candidate / "libforx_net_runtime.a") ||
             fs::exists(candidate / "libforx_container_runtime.a"))) {
            return candidate;
        }
    }
    // Keep a deterministic location for the existing runtime-source fallback.
    return executableDirectory;
}

#if defined(_WIN32)
static std::string windowsAssembly(std::string assembly) {
    const auto eraseFunction = [&](const std::string& name) {
        const std::string declaration = ".type " + name + ", @function\n" + name + ":\n";
        const size_t begin = assembly.find(declaration);
        if (begin == std::string::npos) return;
        const std::string sizeDirective = ".size " + name + ", .-" + name;
        const size_t sizeAt = assembly.find(sizeDirective, begin + declaration.size());
        if (sizeAt == std::string::npos) return;
        size_t end = assembly.find('\n', sizeAt);
        if (end == std::string::npos) end = assembly.size();
        else ++end;
        assembly.erase(begin, end - begin);
    };
    eraseFunction("__forx_any_print");
    eraseFunction("__forx_http_respond");

    auto replaceAll = [&](const std::string& from, const std::string& to) {
        size_t pos = 0;
        while ((pos = assembly.find(from, pos)) != std::string::npos) {
            assembly.replace(pos, from.size(), to);
            pos += to.size();
        }
    };

    // GAS/COFF does not use ELF function metadata or PLT suffixes.
    std::istringstream input(assembly);
    std::ostringstream output;
    std::string line;
    while (std::getline(input, line)) {
        const std::string trimmed = [&] {
            const auto first = line.find_first_not_of(" \\t");
            return first == std::string::npos ? std::string{} : line.substr(first);
        }();
        if (trimmed.rfind(".type ", 0) == 0 || trimmed.rfind(".size ", 0) == 0 ||
            trimmed.rfind(".section .note.GNU-stack", 0) == 0) continue;
        output << line << '\n';
    }
    assembly = output.str();
    replaceAll(".section .rodata", ".section .rdata,\"dr\"");
    replaceAll(".section .bss", ".section .bss,\"bw\"");
    replaceAll("@PLT", "");

    const std::vector<std::pair<std::string, std::string>> symbols = {
        {"forx_container_run", "forx_sysv_container_run"},
        {"forx_container_wait", "forx_sysv_container_wait"},
        {"forx_container_is_running", "forx_sysv_container_is_running"},
        {"forx_container_is_finished", "forx_sysv_container_is_finished"},
        {"forx_container_result", "forx_sysv_container_result"},
        {"forx_container_finish", "forx_sysv_container_finish"},
        {"forx_container_when", "forx_sysv_container_when"},
        {"forx_container_when_wait_all", "forx_sysv_container_when_wait_all"},
        {"forx_container_cancel", "forx_sysv_container_cancel"},
        {"forx_container_release", "forx_sysv_container_release"},
        {"forx_gc_init", "forx_sysv_gc_init"},
        {"forx_gc_shutdown", "forx_sysv_gc_shutdown"},
        {"forx_gc_alloc", "forx_sysv_gc_alloc"},
        {"forx_gc_calloc", "forx_sysv_gc_calloc"},
        {"forx_gc_realloc", "forx_sysv_gc_realloc"},
        {"forx_gc_free", "forx_sysv_gc_free"},
        {"forx_gc_collect", "forx_sysv_gc_collect"},
        {"forx_gc_bytes", "forx_sysv_gc_bytes"},
        {"forx_gc_objects", "forx_sysv_gc_objects"},
        {"forx_defer_mark", "forx_sysv_defer_mark"},
        {"forx_defer_push", "forx_sysv_defer_push"},
        {"forx_defer_run", "forx_sysv_defer_run"},
        {"forx_gc_worker_enter", "forx_sysv_gc_worker_enter"},
        {"forx_gc_worker_leave", "forx_sysv_gc_worker_leave"},
        {"forx_string_length", "forx_sysv_string_length"},
        {"forx_string_contains", "forx_sysv_string_contains"},
        {"forx_string_starts_with", "forx_sysv_string_starts_with"},
        {"forx_string_ends_with", "forx_sysv_string_ends_with"},
        {"forx_string_to_lower", "forx_sysv_string_to_lower"},
        {"forx_string_to_upper", "forx_sysv_string_to_upper"},
        {"forx_string_trim", "forx_sysv_string_trim"},
        {"forx_string_replace", "forx_sysv_string_replace"},
        {"forx_string_substring", "forx_sysv_string_substring"},
        {"forx_string_regex_match", "forx_sysv_string_regex_match"},
        {"forx_string_regex_search", "forx_sysv_string_regex_search"},
        {"forx_string_regex_replace", "forx_sysv_string_regex_replace"},
        {"forx_fs_open", "forx_sysv_fs_open"},
        {"forx_fs_is_open", "forx_sysv_fs_is_open"},
        {"forx_fs_read", "forx_sysv_fs_read"},
        {"forx_fs_write", "forx_sysv_fs_write"},
        {"forx_fs_close", "forx_sysv_fs_close"},
        {"forx_net_init", "forx_sysv_net_init"},
        {"forx_net_connect_host", "forx_sysv_net_connect_host"},
        {"forx_net_udp_connect_host", "forx_sysv_net_udp_connect_host"},
        {"forx_net_socket6", "forx_sysv_net_socket6"},
        {"forx_net_bind_host", "forx_sysv_net_bind_host"},
        {"forx_net_send_to", "forx_sysv_net_send_to"},
        {"forx_net_recv_from", "forx_sysv_net_recv_from"},
        {"forx_net_shutdown", "forx_sysv_net_shutdown"},
        {"forx_net_send_all", "forx_sysv_net_send_all"},
        {"forx_tls_client", "forx_sysv_tls_client"},
        {"forx_tls_server", "forx_sysv_tls_server"},
        {"forx_tls_read", "forx_sysv_tls_read"},
        {"forx_tls_write", "forx_sysv_tls_write"},
        {"forx_tls_close", "forx_sysv_tls_close"},
        {"forx_ws_accept", "forx_sysv_ws_accept"},
        {"forx_ws_connect", "forx_sysv_ws_connect"},
        {"forx_ws_write_client", "forx_sysv_ws_write_client"},
        {"forx_ws_write", "forx_sysv_ws_write"},
        {"forx_ws_read", "forx_sysv_ws_read"},
        {"forx_http_parse", "forx_sysv_http_parse"},
        {"forx_http_method", "forx_sysv_http_method"},
        {"forx_http_path", "forx_sysv_http_path"},
        {"forx_http_body", "forx_sysv_http_body"},
        {"forx_http_header", "forx_sysv_http_header"},
        {"forx_http_request_free", "forx_sysv_http_request_free"},
        {"forx_http_send_request", "forx_sysv_http_send_request"},
        {"forx_http_route_add", "forx_sysv_http_route_add"},
        {"forx_http_respond_full", "forx_sysv_http_respond_full"},
        {"forx_http_dispatch", "forx_sysv_http_dispatch"},
        {"forx_http_use_header", "forx_sysv_http_use_header"},
        {"fgets", "forx_sysv_fgets"},
        {"strlen", "forx_sysv_strlen"},
        {"malloc", "forx_sysv_malloc"},
        {"calloc", "forx_sysv_calloc"},
        {"realloc", "forx_sysv_realloc"},
        {"free", "forx_sysv_free"},
        {"memset", "forx_sysv_memset"},
        {"memcpy", "forx_sysv_memcpy"},
        {"memmove", "forx_sysv_memmove"},
        {"strcpy", "forx_sysv_strcpy"},
        {"strcat", "forx_sysv_strcat"},
        {"strcmp", "forx_sysv_strcmp"},
        {"rand", "forx_sysv_rand"},
        {"srand", "forx_sysv_srand"},
        {"llabs", "forx_sysv_llabs"},
        {"fabs", "forx_sysv_fabs"},
        {"fmin", "forx_sysv_fmin"},
        {"fmax", "forx_sysv_fmax"},
        {"sqrt", "forx_sysv_sqrt"},
        {"pow", "forx_sysv_pow"},
        {"floor", "forx_sysv_floor"},
        {"ceil", "forx_sysv_ceil"},
        {"round", "forx_sysv_round"},
        {"sin", "forx_sysv_sin"},
        {"cos", "forx_sysv_cos"},
        {"tan", "forx_sysv_tan"},
        {"log", "forx_sysv_log"},
        {"exp", "forx_sysv_exp"},
        {"sleep", "forx_sysv_sleep"},
        {"usleep", "forx_sysv_usleep"},
        {"socket", "forx_sysv_socket"},
        {"bind", "forx_sysv_bind"},
        {"listen", "forx_sysv_listen"},
        {"accept", "forx_sysv_accept"},
        {"recv", "forx_sysv_recv"},
        {"send", "forx_sysv_send"},
        {"close", "forx_sysv_close"},
        {"htons", "forx_sysv_htons"},
        {"inet_pton", "forx_sysv_inet_pton"},
        {"connect", "forx_sysv_connect"},
        {"setsockopt", "forx_sysv_setsockopt"}
    };
    for (const auto& entry : symbols) {
        const std::string from = entry.first;
        const std::string to = entry.second;
        for (size_t pos = 0; (pos = assembly.find(from, pos)) != std::string::npos; ) {
            const bool left = pos == 0 || !(std::isalnum(static_cast<unsigned char>(assembly[pos - 1])) || assembly[pos - 1] == '_');
            const size_t after = pos + from.size();
            const bool right = after == assembly.size() || !(std::isalnum(static_cast<unsigned char>(assembly[after])) || assembly[after] == '_');
            if (left && right) { assembly.replace(pos, from.size(), to); pos += to.size(); }
            else pos = after;
        }
    }

    // Variadic CRT references are emitted neither by the Windows std-call
    // codegen nor by the removed variadic assembly helpers.
    replaceAll(".extern printf\n", "");
    replaceAll(".extern scanf\n", "");
    replaceAll(".extern snprintf\n", "");

    // stdin is exposed by a small accessor rather than an ELF data relocation.
    replaceAll(".extern forx_sysv_stdin", "");
    replaceAll(".extern stdin", ".extern forx_sysv_stdin");
    replaceAll("mov rdx, QWORD PTR [rip+stdin]", "call forx_sysv_stdin\n  mov rdx, rax");

    // Replace Linux write/exit syscalls with the native CRT panic routine.
    const std::vector<std::pair<std::string, std::string>> panicBlocks = {
        {"__forx_alloc_panic:\n  mov eax, 44\n  cmp QWORD PTR fs:__forx_handler_top@tpoff, 0\n  jne __forx_catch_trap\n  mov eax, 1\n  mov edi, 2\n  lea rsi, [rip+.Lforx_alloc_message]\n  mov edx, 9\n  syscall\n  mov eax, 60\n  mov edi, 73\n  syscall\n  ud2",
         "__forx_alloc_panic:\n  mov eax, 44\n  sub rsp, 16\n  mov QWORD PTR [rsp], rax\n  call forx_handler_get\n  mov rcx, rax\n  mov rax, QWORD PTR [rsp]\n  add rsp, 16\n  test rcx, rcx\n  jne __forx_catch_trap\n  mov edi, 44\n  lea rsi, [rip+.Lforx_alloc_message]\n  mov edx, 9\n  mov ecx, 73\n  call forx_panic_exit\n  ud2"},
        {"__forx_bounds_panic:\n  mov eax, 42\n  cmp QWORD PTR fs:__forx_handler_top@tpoff, 0\n  jne __forx_catch_trap\n  mov eax, 1\n  mov edi, 2\n  lea rsi, [rip+.Lforx_bounds_message]\n  mov edx, 9\n  syscall\n  mov eax, 60\n  mov edi, 72\n  syscall\n  ud2",
         "__forx_bounds_panic:\n  mov eax, 42\n  sub rsp, 16\n  mov QWORD PTR [rsp], rax\n  call forx_handler_get\n  mov rcx, rax\n  mov rax, QWORD PTR [rsp]\n  add rsp, 16\n  test rcx, rcx\n  jne __forx_catch_trap\n  mov edi, 42\n  lea rsi, [rip+.Lforx_bounds_message]\n  mov edx, 9\n  mov ecx, 72\n  call forx_panic_exit\n  ud2"},
        {"__forx_sleep_panic:\n  mov eax, 46\n  cmp QWORD PTR fs:__forx_handler_top@tpoff, 0\n  jne __forx_catch_trap\n  mov eax, 1\n  mov edi, 2\n  lea rsi, [rip+.Lforx_sleep_message]\n  mov edx, 9\n  syscall\n  mov eax, 60\n  mov edi, 74\n  syscall\n  ud2",
         "__forx_sleep_panic:\n  mov eax, 46\n  sub rsp, 16\n  mov QWORD PTR [rsp], rax\n  call forx_handler_get\n  mov rcx, rax\n  mov rax, QWORD PTR [rsp]\n  add rsp, 16\n  test rcx, rcx\n  jne __forx_catch_trap\n  mov edi, 46\n  lea rsi, [rip+.Lforx_sleep_message]\n  mov edx, 9\n  mov ecx, 74\n  call forx_panic_exit\n  ud2"},
        {"__forx_null_panic:\n  mov eax, 43\n  cmp QWORD PTR fs:__forx_handler_top@tpoff, 0\n  jne __forx_catch_trap\n  mov eax, 1\n  mov edi, 2\n  lea rsi, [rip+.Lforx_null_message]\n  mov edx, 9\n  syscall\n  mov eax, 60\n  mov edi, 71\n  syscall\n  ud2",
         "__forx_null_panic:\n  mov eax, 43\n  sub rsp, 16\n  mov QWORD PTR [rsp], rax\n  call forx_handler_get\n  mov rcx, rax\n  mov rax, QWORD PTR [rsp]\n  add rsp, 16\n  test rcx, rcx\n  jne __forx_catch_trap\n  mov edi, 43\n  lea rsi, [rip+.Lforx_null_message]\n  mov edx, 9\n  mov ecx, 71\n  call forx_panic_exit\n  ud2"},
        {"__forx_arithmetic_panic:\n  mov eax, 45\n  cmp QWORD PTR fs:__forx_handler_top@tpoff, 0\n  jne __forx_catch_trap\n  mov eax, 1\n  mov edi, 2\n  lea rsi, [rip+.Lforx_arithmetic_message]\n  mov edx, 46\n  syscall\n  mov eax, 60\n  mov edi, 70\n  syscall\n  ud2",
         "__forx_arithmetic_panic:\n  mov eax, 45\n  sub rsp, 16\n  mov QWORD PTR [rsp], rax\n  call forx_handler_get\n  mov rcx, rax\n  mov rax, QWORD PTR [rsp]\n  add rsp, 16\n  test rcx, rcx\n  jne __forx_catch_trap\n  mov edi, 45\n  lea rsi, [rip+.Lforx_arithmetic_message]\n  mov edx, 46\n  mov ecx, 70\n  call forx_panic_exit\n  ud2"}
    };
    for (const auto& block : panicBlocks) replaceAll(block.first, block.second);

    // Be tolerant of harmless whitespace changes in the embedded assembly
    // when replacing the five Linux syscall-only panic paths.
    const auto replacePanicBody = [&](const std::string& label, const std::string& replacement) {
        const std::string anchor = label + ":\n";
        const size_t begin = assembly.find(anchor);
        if (begin == std::string::npos) return;
        const size_t instruction = begin + anchor.size();
        const size_t end = assembly.find("ud2", instruction);
        if (end == std::string::npos) return;
        assembly.replace(instruction, end + 3 - instruction, replacement);
    };
    replacePanicBody("__forx_alloc_panic",
        "  mov eax, 44\n  sub rsp, 16\n  mov QWORD PTR [rsp], rax\n  call forx_handler_get\n  mov rcx, rax\n  mov rax, QWORD PTR [rsp]\n  add rsp, 16\n  test rcx, rcx\n  jne __forx_catch_trap\n  mov edi, 44\n  lea rsi, [rip+.Lforx_alloc_message]\n  mov edx, 9\n  mov ecx, 73\n  call forx_panic_exit\n  ud2");
    replacePanicBody("__forx_bounds_panic",
        "  mov eax, 42\n  sub rsp, 16\n  mov QWORD PTR [rsp], rax\n  call forx_handler_get\n  mov rcx, rax\n  mov rax, QWORD PTR [rsp]\n  add rsp, 16\n  test rcx, rcx\n  jne __forx_catch_trap\n  mov edi, 42\n  lea rsi, [rip+.Lforx_bounds_message]\n  mov edx, 9\n  mov ecx, 72\n  call forx_panic_exit\n  ud2");
    replacePanicBody("__forx_sleep_panic",
        "  mov eax, 46\n  sub rsp, 16\n  mov QWORD PTR [rsp], rax\n  call forx_handler_get\n  mov rcx, rax\n  mov rax, QWORD PTR [rsp]\n  add rsp, 16\n  test rcx, rcx\n  jne __forx_catch_trap\n  mov edi, 46\n  lea rsi, [rip+.Lforx_sleep_message]\n  mov edx, 9\n  mov ecx, 74\n  call forx_panic_exit\n  ud2");
    replacePanicBody("__forx_null_panic",
        "  mov eax, 43\n  sub rsp, 16\n  mov QWORD PTR [rsp], rax\n  call forx_handler_get\n  mov rcx, rax\n  mov rax, QWORD PTR [rsp]\n  add rsp, 16\n  test rcx, rcx\n  jne __forx_catch_trap\n  mov edi, 43\n  lea rsi, [rip+.Lforx_null_message]\n  mov edx, 9\n  mov ecx, 71\n  call forx_panic_exit\n  ud2");
    replacePanicBody("__forx_arithmetic_panic",
        "  mov eax, 45\n  sub rsp, 16\n  mov QWORD PTR [rsp], rax\n  call forx_handler_get\n  mov rcx, rax\n  mov rax, QWORD PTR [rsp]\n  add rsp, 16\n  test rcx, rcx\n  jne __forx_catch_trap\n  mov edi, 45\n  lea rsi, [rip+.Lforx_arithmetic_message]\n  mov edx, 46\n  mov ecx, 70\n  call forx_panic_exit\n  ud2");

    replaceAll("mov r11, QWORD PTR fs:__forx_handler_top@tpoff", "sub rsp, 16\n  mov QWORD PTR [rsp], rax\n  call forx_handler_get\n  mov r11, rax\n  mov rax, QWORD PTR [rsp]\n  add rsp, 16");
    replaceAll("mov QWORD PTR fs:__forx_handler_top@tpoff, rdx", "sub rsp, 16\n  mov QWORD PTR [rsp], rax\n  mov QWORD PTR [rsp+8], r11\n  mov rdi, rdx\n  call forx_handler_set\n  mov r11, QWORD PTR [rsp+8]\n  mov rax, QWORD PTR [rsp]\n  add rsp, 16");
    replaceAll("mov QWORD PTR fs:__forx_handler_top@tpoff, rax", "mov rdi, rax\n  call forx_handler_set");

    replaceAll("__forx_msvc_external_", "");

    // Windows CRT invokes main using the Microsoft x64 ABI; this thunk forwards
    // into the compiler's System V internal ABI entry point.
    // The Windows x64 ABI preserves RDI, RSI, and XMM6-XMM15, but the
    // internal System V entry point may clobber all of them. Preserve the full
    // nonvolatile set across this assembly-only ABI boundary.
    // Entry RSP is 8 mod 16. Two pushes retain that alignment; subtracting
    // 200 bytes aligns RSP, reserves 32 bytes of Microsoft shadow space,
    // 160 bytes for XMM6-XMM15, and 8 bytes of padding.
    assembly += "\n.globl main\nmain:\n"
                "  push rdi\n  push rsi\n  sub rsp, 200\n"
                "  movdqu XMMWORD PTR [rsp+32], xmm6\n"
                "  movdqu XMMWORD PTR [rsp+48], xmm7\n"
                "  movdqu XMMWORD PTR [rsp+64], xmm8\n"
                "  movdqu XMMWORD PTR [rsp+80], xmm9\n"
                "  movdqu XMMWORD PTR [rsp+96], xmm10\n"
                "  movdqu XMMWORD PTR [rsp+112], xmm11\n"
                "  movdqu XMMWORD PTR [rsp+128], xmm12\n"
                "  movdqu XMMWORD PTR [rsp+144], xmm13\n"
                "  movdqu XMMWORD PTR [rsp+160], xmm14\n"
                "  movdqu XMMWORD PTR [rsp+176], xmm15\n"
                "  call __forx_main_sysv\n"
                "  movdqu xmm6, XMMWORD PTR [rsp+32]\n"
                "  movdqu xmm7, XMMWORD PTR [rsp+48]\n"
                "  movdqu xmm8, XMMWORD PTR [rsp+64]\n"
                "  movdqu xmm9, XMMWORD PTR [rsp+80]\n"
                "  movdqu xmm10, XMMWORD PTR [rsp+96]\n"
                "  movdqu xmm11, XMMWORD PTR [rsp+112]\n"
                "  movdqu xmm12, XMMWORD PTR [rsp+128]\n"
                "  movdqu xmm13, XMMWORD PTR [rsp+144]\n"
                "  movdqu xmm14, XMMWORD PTR [rsp+160]\n"
                "  movdqu xmm15, XMMWORD PTR [rsp+176]\n"
                "  add rsp, 200\n  pop rsi\n  pop rdi\n"
                "  sub rsp, 8\n  xor edi, edi\n  call forx_sysv_process_exit\n  ud2\n";
    return assembly;
}
#endif

struct CompileResult {
    std::string assembly;
    bool needsNetworkRuntime = false;
    bool needsContainerRuntime = false;
    bool needsFsRuntime = false;
};

static CompileResult compileSource(const fs::path& input) {
    ProjectLoader loader;
    LoadedProject project = loader.load(input);
    SemanticAnalyzer sema(project);
    sema.analyze();
    Optimizer optimizer; optimizer.run(project);
    CodeGenerator codegen(project, sema);
    std::string assembly = optimizeAssembly(codegen.generate());
#if defined(_WIN32)
    assembly = windowsAssembly(std::move(assembly));
#endif
    return {std::move(assembly), project.netImported, project.containerUsed, project.fsImported};
}

static void printUsage() {
    std::cout << "Forx " << VERSION << " - compiler and project manager for x86-64 Windows\n\n"
              << "Usage:\n"
              << "  forx init [dir] [--name NAME] [--force]\n"
              << "  forx install [module ...] [--force]\n"
              << "  forx run [source]\n"
              << "  forx build [source] [-o output] [--emit-asm] [--static] [--strip]\n"
              << "  forx check <file.fx|file.frx>\n"
              << "  forx libs sync|path\n"
              << "  forx config [set|edit]\n"
              << "  forx doctor\n"
              << "  forx command create|delete|list [NAME] [project]\n"
              << "  forx --version\n"
              << "\nThe frx command is an alias of forx.\n";
}

int main(int argc, char** argv) {
    try {
        const char* internalCompiler = std::getenv("FORX_INTERNAL_COMPILER");
        if (!internalCompiler || !*internalCompiler || *internalCompiler == '0') {
            const int managerStatus = runProjectManager(argc, argv);
            if (managerStatus >= 0) return managerStatus;
        }
        if (argc < 2) { printUsage(); return 2; }
        const std::string command = argv[1];
        if (command == "--version" || command == "-v") {
            std::cout << "Forx " << VERSION << " (Oficial)\n";
            return 0;
        }
        if (command == "--help" || command == "-h" || command == "help") { printUsage(); return 0; }
        if (command != "build" && command != "run" && command != "check") {
            printUsage();
            return 2;
        }
        if (argc < 3) { printUsage(); return 2; }
        fs::path input = argv[2];
        const std::string extension = input.extension().string();
        if (extension != ".fx" && extension != ".frx" && extension != ".fg")
            throw CompileError("unsupported source extension '" + extension + "'; use .fx or .frx (legacy .fg is also accepted)");
        if (!fs::exists(input)) throw CompileError("source file not found: '" + input.string() + "'");
        fs::path output;
        bool emitAsm = false;
        bool staticLink = false;
        bool stripBinary = false;
        for (int i = 3; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "-o") {
                if (i + 1 >= argc) throw CompileError("-o requires an output path");
                output = argv[++i];
            } else if (arg == "--emit-asm") emitAsm = true;
            else if (arg == "--static") staticLink = true;
            else if (arg == "--strip") stripBinary = true;
            else throw CompileError("unknown option '" + arg + "'");
        }

        CompileResult result = compileSource(input);
        if (command == "check") {
            std::cout << "OK: " << input.string() << " passed parsing and type checking.\n";
            return 0;
        }

        fs::path tempDir = fs::temp_directory_path() / ("forx-" + std::to_string(currentProcessId()));
        fs::create_directories(tempDir);
        fs::path assemblyPath;
        fs::path binaryPath;
        if (command == "build") {
            if (output.empty()) output = input.stem();
#if defined(_WIN32)
            if (output.extension().empty()) output += ".exe";
#endif
            if (output.is_relative()) output = fs::current_path() / output;
            assemblyPath = output;
            assemblyPath += ".s";
            binaryPath = output;
        } else {
            assemblyPath = tempDir / "program.s";
            binaryPath = tempDir / "program.exe";
        }
        {
            std::ofstream out(assemblyPath, std::ios::binary);
            if (!out) throw CompileError("cannot write assembly file '" + assemblyPath.string() + "'");
            out << result.assembly;
        }
        const fs::path executablePath = currentExecutablePath(argv[0]);
        const fs::path compilerDir = executablePath.parent_path();
        const fs::path runtimeDir = findRuntimeDirectory(compilerDir);
        const auto runtimeSourcePath = [&](const std::string& filename) {
            const std::vector<fs::path> candidates = {
#if defined(_WIN32)
                compilerDir.parent_path() / "src" / "windows_x86_64" / filename,
                compilerDir.parent_path().parent_path() / "src" / "windows_x86_64" / filename
#else
                compilerDir.parent_path() / "src" / filename, // legacy source layout
                compilerDir.parent_path() / "src" / "linux_x86_64" / filename,
                compilerDir.parent_path().parent_path() / "src" / "linux_x86_64" / filename
#endif
            };
            for (const auto& candidate : candidates) {
                std::error_code ec;
                if (fs::is_regular_file(candidate, ec) && !ec) return candidate;
            }
            throw CompileError("runtime source file not found for fallback compilation: '" + filename + "'");
        };
        fs::path runtimeLibrary = runtimeDir / "libforx_net_runtime.a";
        fs::path containerRuntimeLibrary = runtimeDir / "libforx_container_runtime.a";
        fs::path fsRuntimeLibrary = runtimeDir / "libforx_fs_runtime.a";
        fs::path gcRuntimeLibrary = runtimeDir / "libforx_gc_runtime.a";
        bool temporaryRuntimeObject = false;
        bool temporaryContainerRuntime = false;
        bool temporaryGcRuntime = false;
        if (staticLink && result.needsNetworkRuntime)
            throw CompileError("--static is not available for programs importing net/net-http yet; OpenSSL and resolver runtime require dynamic system libraries");
        if (result.needsFsRuntime && !fs::exists(fsRuntimeLibrary)) {
            fsRuntimeLibrary = tempDir / "fs_runtime.o";
            int runtimeCompile = runProcess({ 
#if defined(_WIN32)
                "gcc", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-pthread", "-c",
#else
                "cc", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-fstack-protector-strong", "-D_FORTIFY_SOURCE=2", "-pthread", "-fPIC", "-c",
#endif
                runtimeSourcePath("fs_runtime.c").string(), "-o", fsRuntimeLibrary.string()});
            if (runtimeCompile != 0) throw CompileError("filesystem runtime compilation failed");
        }
        if (result.needsNetworkRuntime && !fs::exists(runtimeLibrary)) {
            runtimeLibrary = tempDir / "net_runtime.o";
            temporaryRuntimeObject = true;
            int runtimeCompile = runProcess({
#if defined(_WIN32)
                "gcc", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-c",
#else
                "cc", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-fstack-protector-strong", "-D_FORTIFY_SOURCE=2", "-fPIC", "-c",
#endif
                runtimeSourcePath("net_runtime.c").string(), "-o", runtimeLibrary.string()});
            if (runtimeCompile != 0) throw CompileError("network runtime compilation failed");
        }
        if (result.needsContainerRuntime && !fs::exists(containerRuntimeLibrary)) {
            containerRuntimeLibrary = tempDir / "container_runtime.o";
            temporaryContainerRuntime = true;
            int runtimeCompile = runProcess({
#if defined(_WIN32)
                "gcc", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-pthread", "-c",
#else
                "cc", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-fstack-protector-strong", "-D_FORTIFY_SOURCE=2", "-pthread", "-fPIC", "-c",
#endif
                runtimeSourcePath("container_runtime.c").string(), "-o", containerRuntimeLibrary.string()});
            if (runtimeCompile != 0) throw CompileError("container runtime compilation failed");
        }
        if (!fs::exists(gcRuntimeLibrary)) {
            gcRuntimeLibrary = tempDir / "gc_runtime.o";
            temporaryGcRuntime = true;
            int runtimeCompile = runProcess({
#if defined(_WIN32)
                "gcc", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-pthread", "-c",
#else
                "cc", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-fstack-protector-strong", "-D_FORTIFY_SOURCE=2", "-pthread", "-fPIC", "-c",
#endif
                runtimeSourcePath("gc_runtime.c").string(), "-o", gcRuntimeLibrary.string()});
            if (runtimeCompile != 0) throw CompileError("garbage collector runtime compilation failed");
        }
        std::vector<std::string> linkArgs;
#if defined(_WIN32)
        linkArgs = {"gcc", "-static", "-x", "assembler", "-o", binaryPath.string(), assemblyPath.string()};
        if (stripBinary) linkArgs.push_back("-s");
#else
        linkArgs = {"cc", "-x", "assembler", "-no-pie"};
        if (staticLink) linkArgs.push_back("-static");
        if (stripBinary) linkArgs.push_back("-s");
        linkArgs.insert(linkArgs.end(), {"-Wl,-z,relro,-z,now,-z,noexecstack", "-o", binaryPath.string(), assemblyPath.string()});
#endif

        // Switch back to automatic file-type detection, then place module objects
        // before runtime archives and system libraries so their references resolve.
        linkArgs.insert(linkArgs.end(), {"-x", "none"});
        if (const char *extraObjects = std::getenv("FORX_EXTRA_LINK_INPUTS")) {
            std::stringstream inputs(extraObjects);
            std::string item;
#if defined(_WIN32)
            while (std::getline(inputs, item, ';')) if (!item.empty()) linkArgs.push_back(item);
#else
            while (std::getline(inputs, item, ':')) if (!item.empty()) linkArgs.push_back(item);
#endif
        }
        #if defined(_WIN32)
        linkArgs.insert(linkArgs.end(), {
            (runtimeDir / "libforx_windows_compat.a").string(),
            fsRuntimeLibrary.string(), containerRuntimeLibrary.string(), gcRuntimeLibrary.string(),
            runtimeLibrary.string(), "-lssl", "-lcrypto", "-lws2_32", "-lcrypt32", "-lbcrypt", "-ladvapi32", "-lsecur32", "-pthread", "-lm"
        });
#else
        if (result.needsNetworkRuntime) linkArgs.insert(linkArgs.end(), {runtimeLibrary.string(), "-lssl", "-lcrypto"});
        if (result.needsContainerRuntime) linkArgs.insert(linkArgs.end(), {containerRuntimeLibrary.string(), "-pthread"});
        if (result.needsFsRuntime) linkArgs.insert(linkArgs.end(), {fsRuntimeLibrary.string(), "-pthread"});
        linkArgs.insert(linkArgs.end(), {gcRuntimeLibrary.string(), "-pthread"});
        linkArgs.push_back("-lm");
#endif
        if (const char *extraLibraries = std::getenv("FORX_EXTRA_LIBS")) {
            std::stringstream libraries(extraLibraries);
            std::string item;
            while (std::getline(libraries, item, ';')) {
                if (item.empty()) continue;
                if (!std::all_of(item.begin(), item.end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '+' || c == '-'; }))
                    throw CompileError("invalid native module library name");
                linkArgs.push_back("-l" + item);
            }
        }
        int linkStatus = runProcess(linkArgs);
        if (linkStatus != 0) {
            if (command == "run") { fs::remove_all(tempDir); }
            throw CompileError("native assembler/linker failed with exit code " + std::to_string(linkStatus));
        }
        if (command == "build") {
            if (!emitAsm) fs::remove(assemblyPath);
            if (temporaryRuntimeObject) fs::remove(runtimeLibrary);
            if (temporaryContainerRuntime) fs::remove(containerRuntimeLibrary);
            if (temporaryGcRuntime) fs::remove(gcRuntimeLibrary);
            if (result.needsFsRuntime && fsRuntimeLibrary.parent_path() == tempDir) fs::remove(fsRuntimeLibrary);
            std::cout << "Built native executable: " << binaryPath.string() << "\n";
            if (emitAsm) std::cout << "Assembly: " << assemblyPath.string() << "\n";
            return 0;
        }
        int programStatus = runProcess({binaryPath.string()});
        fs::remove_all(tempDir);
        return programStatus;
    } catch (const CompileError& e) {
        std::cerr << e.line << ":" << e.column << " " << e.code << "\n";
        // Message text is hidden by default; FORX_VERBOSE=1 shows it for debugging.
        if (const char* verbose = std::getenv("FORX_VERBOSE"); verbose && *verbose && *verbose != '0')
            std::cerr << "  " << e.what() << "\n";
        return 1;
    } catch (const std::exception&) {
        std::cerr << "1:1 E999\n";
        return 1;
    }
}
