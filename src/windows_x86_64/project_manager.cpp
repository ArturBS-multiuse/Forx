#include "project_manager.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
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
#include <vector>

namespace fs = std::filesystem;

namespace {

struct Json {
    enum class Kind { Null, Boolean, Number, String, Array, Object };
    Kind kind = Kind::Null;
    std::string scalar;
    std::vector<Json> array;
    std::map<std::string, Json> object;

    static Json objectValue() { Json value; value.kind = Kind::Object; return value; }
    static Json arrayValue() { Json value; value.kind = Kind::Array; return value; }
    static Json stringValue(const std::string& text) {
        Json value; value.kind = Kind::String; value.scalar = text; return value;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& input) : input_(input) {}

    Json parse() {
        skipSpace();
        Json value = parseValue();
        skipSpace();
        if (position_ != input_.size()) fail("unexpected text after JSON value");
        return value;
    }

private:
    const std::string& input_;
    size_t position_ = 0;

    [[noreturn]] void fail(const std::string& message) const {
        throw std::runtime_error("invalid JSON at byte " + std::to_string(position_) + ": " + message);
    }

    void skipSpace() {
        while (position_ < input_.size() &&
               std::isspace(static_cast<unsigned char>(input_[position_]))) ++position_;
    }

    bool consume(char expected) {
        if (position_ < input_.size() && input_[position_] == expected) {
            ++position_;
            return true;
        }
        return false;
    }

    static void appendUtf8(std::string& out, unsigned int codepoint) {
        if (codepoint <= 0x7f) out += static_cast<char>(codepoint);
        else if (codepoint <= 0x7ff) {
            out += static_cast<char>(0xc0 | (codepoint >> 6));
            out += static_cast<char>(0x80 | (codepoint & 0x3f));
        } else {
            out += static_cast<char>(0xe0 | (codepoint >> 12));
            out += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f));
            out += static_cast<char>(0x80 | (codepoint & 0x3f));
        }
    }

    unsigned int hex4() {
        if (position_ + 4 > input_.size()) fail("incomplete Unicode escape");
        unsigned int value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = input_[position_++];
            value <<= 4;
            if (c >= '0' && c <= '9') value |= static_cast<unsigned int>(c - '0');
            else if (c >= 'a' && c <= 'f') value |= static_cast<unsigned int>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= static_cast<unsigned int>(c - 'A' + 10);
            else fail("invalid Unicode escape");
        }
        return value;
    }

    std::string parseString() {
        if (!consume('"')) fail("expected string");
        std::string out;
        while (position_ < input_.size()) {
            char c = input_[position_++];
            if (c == '"') return out;
            if (static_cast<unsigned char>(c) < 0x20) fail("control character in string");
            if (c != '\\') { out += c; continue; }
            if (position_ >= input_.size()) fail("incomplete escape");
            const char escaped = input_[position_++];
            switch (escaped) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': appendUtf8(out, hex4()); break;
                default: fail("unknown escape");
            }
        }
        fail("unterminated string");
    }

    Json parseValue() {
        skipSpace();
        if (position_ >= input_.size()) fail("expected a value");
        if (input_[position_] == '"') {
            Json value; value.kind = Json::Kind::String; value.scalar = parseString(); return value;
        }
        if (consume('{')) {
            Json value = Json::objectValue();
            skipSpace();
            if (consume('}')) return value;
            for (;;) {
                skipSpace();
                const std::string key = parseString();
                skipSpace();
                if (!consume(':')) fail("expected ':' after object key");
                value.object[key] = parseValue();
                skipSpace();
                if (consume('}')) return value;
                if (!consume(',')) fail("expected ',' or '}' in object");
            }
        }
        if (consume('[')) {
            Json value = Json::arrayValue();
            skipSpace();
            if (consume(']')) return value;
            for (;;) {
                value.array.push_back(parseValue());
                skipSpace();
                if (consume(']')) return value;
                if (!consume(',')) fail("expected ',' or ']' in array");
            }
        }
        for (const auto& literal : {std::pair<std::string, Json::Kind>{"true", Json::Kind::Boolean},
                                    {"false", Json::Kind::Boolean},
                                    {"null", Json::Kind::Null}}) {
            if (input_.compare(position_, literal.first.size(), literal.first) == 0) {
                position_ += literal.first.size();
                Json value; value.kind = literal.second; value.scalar = literal.first; return value;
            }
        }
        const size_t start = position_;
        if (input_[position_] == '-') ++position_;
        while (position_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[position_]))) ++position_;
        if (position_ < input_.size() && input_[position_] == '.') {
            ++position_;
            while (position_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[position_]))) ++position_;
        }
        if (position_ < input_.size() && (input_[position_] == 'e' || input_[position_] == 'E')) {
            ++position_;
            if (position_ < input_.size() && (input_[position_] == '+' || input_[position_] == '-')) ++position_;
            while (position_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[position_]))) ++position_;
        }
        if (position_ == start) fail("unexpected token");
        Json value; value.kind = Json::Kind::Number; value.scalar = input_.substr(start, position_ - start); return value;
    }
};

static std::string jsonEscape(const std::string& text) {
    std::string out = "\"";
    for (unsigned char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    const char hex[] = "0123456789abcdef";
                    out += "\\u00";
                    out += hex[(c >> 4) & 0xf];
                    out += hex[c & 0xf];
                } else out += static_cast<char>(c);
        }
    }
    out += '"';
    return out;
}

static std::string serializeJson(const Json& value, int depth = 0) {
    const std::string pad(static_cast<size_t>(depth) * 2, ' ');
    const std::string childPad(static_cast<size_t>(depth + 1) * 2, ' ');
    switch (value.kind) {
        case Json::Kind::Null: return "null";
        case Json::Kind::Boolean:
        case Json::Kind::Number: return value.scalar;
        case Json::Kind::String: return jsonEscape(value.scalar);
        case Json::Kind::Array: {
            if (value.array.empty()) return "[]";
            std::string out = "[\n";
            for (size_t i = 0; i < value.array.size(); ++i) {
                out += childPad + serializeJson(value.array[i], depth + 1);
                out += (i + 1 == value.array.size()) ? "\n" : ",\n";
            }
            return out + pad + "]";
        }
        case Json::Kind::Object: {
            if (value.object.empty()) return "{}";
            std::string out = "{\n";
            size_t index = 0;
            for (const auto& item : value.object) {
                out += childPad + jsonEscape(item.first) + ": " + serializeJson(item.second, depth + 1);
                out += (++index == value.object.size()) ? "\n" : ",\n";
            }
            return out + pad + "}";
        }
    }
    return "null";
}

static Json readJsonFile(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + path.string());
    std::ostringstream contents;
    contents << input.rdbuf();
    return JsonParser(contents.str()).parse();
}

static void writeJsonFile(const fs::path& path, const Json& value) {
    fs::create_directories(path.parent_path());
    const fs::path temporary = path.string() + ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) throw std::runtime_error("cannot write " + temporary.string());
        output << serializeJson(value) << '\n';
        if (!output) throw std::runtime_error("failed writing " + temporary.string());
    }
    std::error_code ec;
    fs::rename(temporary, path, ec);
    if (ec) {
        fs::remove(path, ec);
        ec.clear();
        fs::rename(temporary, path, ec);
        if (ec) throw std::runtime_error("cannot replace " + path.string() + ": " + ec.message());
    }
}

static const Json* field(const Json& value, const std::string& name) {
    if (value.kind != Json::Kind::Object) return nullptr;
    const auto it = value.object.find(name);
    return it == value.object.end() ? nullptr : &it->second;
}

static std::string stringField(const Json& value, const std::string& name,
                               const std::string& fallback = {}) {
    const Json* item = field(value, name);
    return item && item->kind == Json::Kind::String ? item->scalar : fallback;
}

static std::vector<std::string> stringArrayField(const Json& value, const std::string& name) {
    std::vector<std::string> out;
    const Json* item = field(value, name);
    if (!item) return out;
    if (item->kind != Json::Kind::Array) throw std::runtime_error("'" + name + "' must be a JSON array");
    for (const auto& entry : item->array) {
        if (entry.kind != Json::Kind::String) throw std::runtime_error("entries in '" + name + "' must be strings");
        out.push_back(entry.scalar);
    }
    return out;
}

static std::string homeDirectory() {
#if defined(_WIN32)
    if (const char* home = std::getenv("USERPROFILE")) if (*home) return home;
#else
    if (const char* home = std::getenv("HOME")) if (*home) return home;
#endif
    throw std::runtime_error("home directory environment variable is not set");
}

static fs::path configFile() {
#if defined(_WIN32)
    if (const char* appData = std::getenv("APPDATA")) if (*appData) return fs::path(appData) / "Forx" / "config.json";
    return fs::path(homeDirectory()) / "AppData" / "Roaming" / "Forx" / "config.json";
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME")) {
        if (*xdg) return fs::path(xdg) / "forx" / "config.json";
    }
    return fs::path(homeDirectory()) / ".config" / "forx" / "config.json";
#endif
}

static Json loadConfig() {
    const fs::path path = configFile();
    if (!fs::exists(path)) return Json::objectValue();
    Json config = readJsonFile(path);
    if (config.kind != Json::Kind::Object) throw std::runtime_error("configuration root must be a JSON object");
    return config;
}

static fs::path modulesLocation() {
    const Json config = loadConfig();
    const std::string configured = stringField(config, "Modules Location");
    if (!configured.empty()) return fs::absolute(fs::path(configured)).lexically_normal();
#if defined(_WIN32)
    if (const char* appData = std::getenv("APPDATA")) if (*appData) return fs::path(appData) / "Forx" / "modules";
    return fs::path(homeDirectory()) / "AppData" / "Roaming" / "Forx" / "modules";
#else
    if (const char* xdg = std::getenv("XDG_DATA_HOME")) {
        if (*xdg) return fs::path(xdg) / "forx" / "modules";
    }
    return fs::path(homeDirectory()) / ".local" / "share" / "forx" / "modules";
#endif
}

static fs::path executablePath(const char* argv0) {
#if defined(_WIN32)
    char modulePath[32768];
    const DWORD moduleLength = GetModuleFileNameA(nullptr, modulePath, static_cast<DWORD>(sizeof(modulePath)));
    if (moduleLength > 0 && moduleLength < sizeof(modulePath))
        return fs::path(std::string(modulePath, moduleLength));
#else
    char buffer[4096];
    const ssize_t length = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (length > 0 && static_cast<size_t>(length) < sizeof(buffer)) {
        buffer[length] = '\0';
        return fs::path(buffer);
    }
#endif
    fs::path argument = argv0 ? fs::path(argv0) : fs::path();
    if (argument.has_parent_path()) {
        std::error_code ec;
        fs::path canonical = fs::canonical(argument, ec);
        if (!ec) return canonical;
    }
    return argument;
}

static std::string compilerCommand(const char* argv0) {
    if (const char* configured = std::getenv("FORX_COMPILER")) if (*configured) return configured;
    const fs::path path = executablePath(argv0);
    return path.empty() ? "forx" : path.string();
}

static int runProcess(const std::vector<std::string>& args) {
    if (args.empty()) throw std::runtime_error("cannot execute an empty command");
#if defined(_WIN32)
    std::vector<const char*> argv;
    argv.reserve(args.size() + 1);
    for (const auto& arg : args) argv.push_back(arg.c_str());
    argv.push_back(nullptr);
    const intptr_t status = _spawnvp(_P_WAIT, args[0].c_str(), argv.data());
    if (status == -1) throw std::runtime_error("cannot execute " + args[0] + ": " + std::string(std::strerror(errno)));
    return static_cast<int>(status);
#else
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (const auto& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);
    pid_t child = fork();
    if (child < 0) throw std::runtime_error("fork failed: " + std::string(std::strerror(errno)));
    if (child == 0) {
        if (args[0].find('/') != std::string::npos) execv(args[0].c_str(), argv.data());
        else execvp(argv[0], argv.data());
        std::cerr << "cannot execute " << args[0] << ": " << std::strerror(errno) << '\\n';
        _exit(127);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) throw std::runtime_error("waitpid failed: " + std::string(std::strerror(errno)));
    }
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 1;
#endif
}

static int setEnvironmentValue(const char* name, const char* value) {
#if defined(_WIN32)
    return _putenv_s(name, value ? value : "");
#else
    return value ? ::setenv(name, value, 1) : ::unsetenv(name);
#endif
}

static int runCompilerProcess(const std::vector<std::string>& args) {
    const char* previousValue = std::getenv("FORX_INTERNAL_COMPILER");
    const bool hadPreviousValue = previousValue != nullptr;
    const std::string savedValue = previousValue ? previousValue : "";
    if (setEnvironmentValue("FORX_INTERNAL_COMPILER", "1") != 0)
        throw std::runtime_error("could not set internal compiler mode");

    try {
        const int status = runProcess(args);
        if (hadPreviousValue) setEnvironmentValue("FORX_INTERNAL_COMPILER", savedValue.c_str());
        else setEnvironmentValue("FORX_INTERNAL_COMPILER", nullptr);
        return status;
    } catch (...) {
        if (hadPreviousValue) setEnvironmentValue("FORX_INTERNAL_COMPILER", savedValue.c_str());
        else setEnvironmentValue("FORX_INTERNAL_COMPILER", nullptr);
        throw;
    }
}

static bool executableOnPath(const std::string& command) {
    const char* pathValue = std::getenv("PATH");
    if (!pathValue) return false;
#if defined(_WIN32)
    std::stringstream paths(pathValue);
    std::string item;
    while (std::getline(paths, item, ';')) {
        fs::path candidate = (item.empty() ? fs::path(".") : fs::path(item)) / command;
        if (candidate.extension().empty()) candidate += ".exe";
        if (fs::is_regular_file(candidate)) return true;
    }
#else
    std::stringstream paths(pathValue);
    std::string item;
    while (std::getline(paths, item, ':')) {
        fs::path candidate = (item.empty() ? fs::path(".") : fs::path(item)) / command;
        if (::access(candidate.c_str(), X_OK) == 0) return true;
    }
#endif
    return false;
}

static bool safeModuleName(const std::string& name) {
    if (name.empty() || name == "." || name == "..") return false;
    return std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_' || c == '-';
    });
}

static bool safeRelativePath(const std::string& name) {
    const fs::path path(name);
    if (path.empty() || path.is_absolute()) return false;
    for (const auto& component : path) if (component == "..") return false;
    return true;
}

static fs::path findProjectRoot() {
    fs::path current = fs::current_path();
    for (;;) {
        if (fs::is_regular_file(current / "moma")) return current;
        const fs::path parent = current.parent_path();
        if (parent == current || parent.empty()) break;
        current = parent;
    }
    return {};
}

static void copyModuleDirectory(const fs::path& source, const fs::path& destination) {
    if (!fs::is_directory(source)) throw std::runtime_error("module directory not found: " + source.string());
    fs::create_directories(destination);
    for (const auto& entry : fs::directory_iterator(source)) {
        const auto status = entry.symlink_status();
        if (fs::is_symlink(status)) throw std::runtime_error("module contains a symbolic link: " + entry.path().string());
        const fs::path target = destination / entry.path().filename();
        if (fs::is_directory(status)) {
            copyModuleDirectory(entry.path(), target);
        } else if (fs::is_regular_file(status)) {
            fs::copy_file(entry.path(), target, fs::copy_options::overwrite_existing);
        }
    }
}

static std::vector<std::string> manifestDependencies(const fs::path& projectRoot) {
    const Json manifest = readJsonFile(projectRoot / "moma");
    if (manifest.kind != Json::Kind::Object) throw std::runtime_error("moma must contain a JSON object");
    const Json* dependencies = field(manifest, "dependencies");
    if (!dependencies) return {};
    if (dependencies->kind != Json::Kind::Object) throw std::runtime_error("'dependencies' in moma must be an object");
    std::vector<std::string> modules;
    for (const auto& item : dependencies->object) modules.push_back(item.first);
    return modules;
}

static Json readModuleMetadata(const fs::path& moduleDirectory) {
    const fs::path metadata = moduleDirectory / "module.json";
    if (!fs::exists(metadata)) {
        Json empty = Json::objectValue();
        empty.object["native_sources"] = Json::arrayValue();
        empty.object["link"] = Json::arrayValue();
        return empty;
    }
    Json value = readJsonFile(metadata);
    if (value.kind != Json::Kind::Object) throw std::runtime_error("module.json in " + moduleDirectory.string() + " must be an object");
    const std::string declaredName = stringField(value, "name");
    if (!declaredName.empty() && declaredName != moduleDirectory.filename().string())
        throw std::runtime_error("module.json name does not match directory " + moduleDirectory.filename().string());
    return value;
}

static std::vector<std::string> requestedModules(int argc, char** argv, int firstArg, bool& force) {
    std::vector<std::string> modules;
    for (int i = firstArg; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--force") force = true;
        else if (arg.rfind("--", 0) == 0) throw std::runtime_error("unknown install option: " + arg);
        else modules.push_back(arg);
    }
    return modules;
}

static int syncLibraries(bool quiet = false);

static void installModules(const fs::path& projectRoot,
                           const std::vector<std::string>& requested,
                           bool force,
                           bool quiet = false) {
    std::vector<std::string> modules = requested.empty() ? manifestDependencies(projectRoot) : requested;
    if (modules.empty()) {
        if (!quiet) std::cout << "No dependencies to install.\n";
        return;
    }

    bool needsDownload = false;
    for (const auto& module : modules) {
        if (!safeModuleName(module)) throw std::runtime_error("invalid module name: " + module);
        const fs::path installed = projectRoot / "fxm" / module;
        if (force || !fs::is_directory(installed)) needsDownload = true;
    }

    const fs::path registry = modulesLocation();
    if (needsDownload) {
        const Json config = loadConfig();
        const bool customLocation = !stringField(config, "Modules Location").empty();
        // The default registry is the official ForxLibs checkout. Fetch it automatically
        // when a project needs a module; explicit non-Git local paths remain supported.
        if (!customLocation || fs::exists(registry / ".git")) {
            const int status = syncLibraries(quiet);
            if (status != 0)
                throw std::runtime_error("could not download modules from the official ForxLibs repository");
        }
    }

    const fs::path projectModules = projectRoot / "fxm";
    fs::create_directories(projectModules);
    for (const auto& module : modules) {
        const fs::path installed = projectModules / module;
        if (fs::is_directory(installed) && !force) {
            if (!quiet) std::cout << "Already installed: " << module << '\n';
            continue;
        }
        const fs::path source = registry / module;
        if (!fs::is_directory(source)) {
            throw std::runtime_error("module '" + module + "' was not found in " + registry.string() +
                                     "; check the module name or configure a valid 'Modules Location'");
        }
        (void)readModuleMetadata(source);
        const fs::path temporary = projectModules / (module + ".installing");
        std::error_code ec;
        fs::remove_all(temporary, ec);
        copyModuleDirectory(source, temporary);
        if (fs::exists(installed)) fs::remove_all(installed);
        fs::rename(temporary, installed);
        if (!quiet) std::cout << "Installed: " << module << '\n';
    }
}

static std::vector<std::string> installedModuleNames(const fs::path& projectRoot) {
    std::vector<std::string> modules;
    const fs::path directory = projectRoot / "fxm";
    if (!fs::is_directory(directory)) return modules;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.is_directory() && safeModuleName(entry.path().filename().string()))
            modules.push_back(entry.path().filename().string());
    }
    std::sort(modules.begin(), modules.end());
    return modules;
}

static void compileNativeModules(const fs::path& projectRoot,
                                 std::vector<std::string>& objects,
                                 std::vector<std::string>& libraries) {
    const fs::path outputRoot = projectRoot / "build" / "native";
    fs::create_directories(outputRoot);
    const char* configuredCc = std::getenv("CC");
#if defined(_WIN32)
    const std::string cc = configuredCc && *configuredCc ? configuredCc : "gcc";
#else
    const std::string cc = configuredCc && *configuredCc ? configuredCc : "cc";
#endif
    for (const auto& module : installedModuleNames(projectRoot)) {
        const fs::path moduleDirectory = projectRoot / "fxm" / module;
        const Json metadata = readModuleMetadata(moduleDirectory);
        const auto sources = stringArrayField(metadata, "native_sources");
        const auto moduleLibraries = stringArrayField(metadata, "link");
        for (const auto& library : moduleLibraries) {
            if (library.empty() || !std::all_of(library.begin(), library.end(), [](unsigned char c) {
                    return std::isalnum(c) || c == '_' || c == '+' || c == '-';
                })) throw std::runtime_error("invalid native link library in module " + module + ": " + library);
            if (std::find(libraries.begin(), libraries.end(), library) == libraries.end())
                libraries.push_back(library);
        }
        const fs::path moduleOutput = outputRoot / module;
        fs::create_directories(moduleOutput);
        size_t index = 0;
        for (const auto& sourceName : sources) {
            if (!safeRelativePath(sourceName)) throw std::runtime_error("unsafe native source path in module " + module);
            const fs::path source = moduleDirectory / sourceName;
            if (!fs::is_regular_file(source)) throw std::runtime_error("native source not found: " + source.string());
            const fs::path object = moduleOutput / (std::to_string(index++) + "-" + source.filename().string() + ".o");
            const int status = runProcess({
#if defined(_WIN32)
                cc, "-O2", "-Wall", "-Wextra", "-c",
#else
                cc, "-O2", "-fPIC", "-fstack-protector-strong", "-D_FORTIFY_SOURCE=2",
                "-Wall", "-Wextra", "-c",
#endif
                source.string(), "-I", moduleDirectory.string(), "-o", object.string()});
            if (status != 0) throw std::runtime_error("native compilation failed for module " + module);
            objects.push_back(fs::absolute(object).string());
        }
    }
}

static std::string join(const std::vector<std::string>& items, char separator) {
    std::string out;
    for (const auto& item : items) {
        if (!out.empty()) out += separator;
        out += item;
    }
    return out;
}

static int createProject(int argc, char** argv) {
    fs::path target = fs::current_path();
    std::string name;
    bool force = false;
    bool targetProvided = false;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--force") force = true;
        else if (arg == "--name") {
            if (++i >= argc) throw std::runtime_error("--name requires a value");
            name = argv[i];
        } else if (arg.rfind("--", 0) == 0) throw std::runtime_error("unknown init option: " + arg);
        else if (!targetProvided) { target = arg; targetProvided = true; }
        else throw std::runtime_error("unexpected init argument: " + arg);
    }
    target = fs::absolute(target).lexically_normal();
    if (name.empty()) name = target.filename().string();
    if (name.empty()) name = "forx-app";
    for (unsigned char c : name) {
        if (!(std::isalnum(c) || c == '-' || c == '_'))
            throw std::runtime_error("project name may contain only letters, digits, '-' and '_'");
    }
    fs::create_directories(target / "fxm");
    fs::create_directories(target / "build");
    const fs::path mainFile = target / "main.fx";
    const fs::path manifestFile = target / "moma";
    if (fs::exists(mainFile) && !force) throw std::runtime_error(mainFile.string() + " already exists (use --force to replace it)");
    if (fs::exists(manifestFile) && !force) throw std::runtime_error(manifestFile.string() + " already exists (use --force to replace it)");
    {
        std::ofstream main(mainFile, std::ios::binary | std::ios::trunc);
        if (!main) throw std::runtime_error("cannot create " + mainFile.string());
        main << "import \"std\";\n\nstd.println(\"Hello, world!\");\n";
    }
    Json manifest = Json::objectValue();
    Json manifestVersion;
    manifestVersion.kind = Json::Kind::Number;
    manifestVersion.scalar = "1";
    manifest.object["manifestVersion"] = std::move(manifestVersion);
    manifest.object["name"] = Json::stringValue(name);
    manifest.object["version"] = Json::stringValue("0.1.0");
    manifest.object["dependencies"] = Json::objectValue();
    writeJsonFile(manifestFile, manifest);
    std::cout << "Initialized Forx project: " << target.string() << '\n';
    return 0;
}

static int commandInstall(int argc, char** argv) {
    const fs::path root = findProjectRoot();
    if (root.empty()) throw std::runtime_error("no moma manifest found; run 'forx init' first");
    bool force = false;
    const auto modules = requestedModules(argc, argv, 2, force);
    installModules(root, modules, force);
    return 0;
}

static int runProjectBuild(const std::string& mode, int argc, char** argv, const char* argv0) {
    const fs::path root = findProjectRoot();
    if (root.empty()) throw std::runtime_error("no moma manifest found; run 'forx init' first");
    fs::path source = "main.fx";
    int optionStart = 2;
    if (argc > 2 && argv[2][0] != '-') { source = argv[2]; optionStart = 3; }
    source = source.is_absolute() ? source : root / source;
    if (!fs::is_regular_file(source)) throw std::runtime_error("source file not found: " + source.string());

    // Resolve manifest dependencies before invoking the compiler. Already-installed
    // modules are kept in place; missing modules are fetched from the official registry.
    installModules(root, {}, false, true);
    std::vector<std::string> objects, libraries;
    compileNativeModules(root, objects, libraries);
    #if defined(_WIN32)
    if (!objects.empty()) setEnvironmentValue("FORX_EXTRA_LINK_INPUTS", join(objects, ';').c_str());
#else
    if (!objects.empty()) setEnvironmentValue("FORX_EXTRA_LINK_INPUTS", join(objects, ':').c_str());
#endif
    if (!libraries.empty()) setEnvironmentValue("FORX_EXTRA_LIBS", join(libraries, ';').c_str());

    std::vector<std::string> command = {compilerCommand(argv0), mode, source.string()};
    if (mode == "build") {
        fs::path output = root / "build" / root.filename();
        for (int i = optionStart; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "-o") {
                if (++i >= argc) throw std::runtime_error("-o requires a path");
                output = argv[i];
                if (output.is_relative()) output = root / output;
                command.push_back("-o");
                command.push_back(output.string());
            } else if (arg == "--emit-asm" || arg == "--static" || arg == "--strip") command.push_back(arg);
            else throw std::runtime_error("unknown build option: " + arg);
        }
        if (std::find(command.begin(), command.end(), "-o") == command.end()) {
            command.push_back("-o");
            command.push_back(output.string());
        }
    } else if (optionStart < argc) {
        throw std::runtime_error("run does not accept compiler options; pass a source file or omit it");
    }
    return runCompilerProcess(command);
}

static int syncLibraries(bool quiet) {
    const fs::path target = modulesLocation();
    const fs::path parent = target.parent_path();
    fs::create_directories(parent);
    if (fs::exists(target / ".git")) {
        const int status = runProcess({"git", "-C", target.string(), "pull", "--ff-only", "--quiet"});
        if (status != 0) return status;
    } else {
        if (fs::exists(target) && !fs::is_empty(target))
            throw std::runtime_error("Modules Location exists but is not a Git checkout: " + target.string());
        if (fs::exists(target)) fs::remove(target);
        const int status = runProcess({"git", "clone", "--depth", "1", "--quiet",
                                       "https://github.com/ArturBS-multiuse/ForxLibs.git", target.string()});
        if (status != 0) return status;
    }
    if (!quiet) std::cout << "Official ForxLibs synchronized: " << target.string() << '\n';
    return 0;
}

static int configCommand(int argc, char** argv) {
    if (argc == 2) {
        std::cout << serializeJson(loadConfig()) << '\n';
        return 0;
    }
    const std::string action = argv[2];
    if (action == "set") {
        if (argc < 5) throw std::runtime_error("usage: forx config set \"Modules Location\" <path>");
        const std::string key = argv[3];
        if (key != "Modules Location") throw std::runtime_error("unknown configuration key: " + key);
        std::string value = argv[4];
        for (int i = 5; i < argc; ++i) value += " " + std::string(argv[i]);
        Json config = loadConfig();
        config.object[key] = Json::stringValue(value);
        writeJsonFile(configFile(), config);
        std::cout << key << " = " << value << '\n';
        return 0;
    }
    if (action == "edit") {
        Json config = loadConfig();
        std::string current = stringField(config, "Modules Location", modulesLocation().string());
        std::cout << "Modules Location [" << current << "]: ";
        std::string value;
        std::getline(std::cin, value);
        if (!value.empty()) config.object["Modules Location"] = Json::stringValue(value);
        writeJsonFile(configFile(), config);
        return 0;
    }
    throw std::runtime_error("usage: forx config [set|edit]");
}

static int doctorCommand(const char* argv0) {
    bool ok = true;
    const std::string compiler = compilerCommand(argv0);
    if (fs::exists(compiler)
#if defined(_WIN32)
        && ::_access(compiler.c_str(), 0) == 0
#else
        && ::access(compiler.c_str(), X_OK) == 0
#endif
    )
        std::cout << "[ok] compiler: " << compiler << '\n';
    else {
        std::cout << "[fail] compiler: " << compiler << '\n';
        ok = false;
    }
#if defined(_WIN32)
    for (const char* tool : {"gcc", "as", "git"}) {
#else
    for (const char* tool : {"cc", "as", "git"}) {
#endif
        if (executableOnPath(tool)) std::cout << "[ok] " << tool << '\n';
        else { std::cout << "[missing] " << tool << '\n'; ok = false; }
    }
    const fs::path modules = modulesLocation();
    if (fs::is_directory(modules)) std::cout << "[ok] modules: " << modules.string() << '\n';
    else std::cout << "[missing] modules: " << modules.string() << " (run 'forx libs sync')\n";
    return ok ? 0 : 1;
}

static int commandShortcuts(int argc, char** argv, const char* argv0) {
    if (argc < 3) throw std::runtime_error("usage: forx command create|delete|list [NAME] [project]");
    const std::string action = argv[2];
    const char* configuredDir = std::getenv("FRX_BIN_DIR");
    const fs::path binDirectory = configuredDir && *configuredDir
        ? fs::path(configuredDir) : fs::path(homeDirectory()) / ".local" / "bin";
    fs::create_directories(binDirectory);
    if (action == "list") {
        const std::string filter = argc >= 4 ? argv[3] : "";
        for (const auto& entry : fs::directory_iterator(binDirectory)) {
            if (!entry.is_regular_file()) continue;
            const std::string name = entry.path().filename().string();
            if (filter.empty() || name == filter) std::cout << name << '\n';
        }
        return 0;
    }
    if (argc < 4) throw std::runtime_error("command " + action + " requires a name");
    const std::string name = argv[3];
    if (!safeModuleName(name)) throw std::runtime_error("invalid shortcut name: " + name);
#if defined(_WIN32)
    const fs::path shortcut = binDirectory / (name + ".cmd");
#else
    const fs::path shortcut = binDirectory / name;
#endif
    if (action == "delete") {
        if (!fs::exists(shortcut)) throw std::runtime_error("shortcut not found: " + shortcut.string());
        fs::remove(shortcut);
        std::cout << "Deleted shortcut: " << name << '\n';
        return 0;
    }
    if (action != "create") throw std::runtime_error("unknown command action: " + action);
    const fs::path project = argc >= 5 ? fs::absolute(argv[4]).lexically_normal() : fs::current_path();
    if (!fs::is_regular_file(project / "moma")) throw std::runtime_error("project manifest not found: " + (project / "moma").string());
    const std::string binary = executablePath(argv0).string();
    std::ofstream script(shortcut, std::ios::binary | std::ios::trunc);
    if (!script) throw std::runtime_error("cannot create shortcut: " + shortcut.string());
#if defined(_WIN32)
    script << "@echo off\r\ncd /d \"" << project.string() << "\"\r\n\"" << binary << "\" run %*\r\n";
#else
    auto shellQuote = [](const std::string& value) {
        std::string out = "'";
        for (char c : value) out += c == '\'' ? "'\\''" : std::string(1, c);
        return out + "'";
    };
    script << "#!/bin/sh\ncd " << shellQuote(project.string()) << " || exit 1\nexec "
           << shellQuote(binary) << " run \"$@\"\n";
#endif
    script.close();
    if (!script) throw std::runtime_error("failed to write shortcut: " + shortcut.string());
#if !defined(_WIN32)
    fs::permissions(shortcut, fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write |
                              fs::perms::group_exec | fs::perms::group_read |
                              fs::perms::others_exec | fs::perms::others_read,
                    fs::perm_options::replace);
#endif
    std::cout << "Created shortcut: " << shortcut.string() << '\n';
    return 0;
}

static void printManagerUsage() {
    std::cout
        << "Forx 1.2.01 - compiler and project manager\n\n"
        << "Usage:\n"
        << "  forx init [dir] [--name NAME] [--force]\n"
        << "  forx install [module ...] [--force]\n"
        << "  forx run [source]\n"
        << "  forx build [source] [-o output] [--emit-asm] [--static] [--strip]\n"
        << "  forx check <source.fx>\n"
        << "  forx libs sync|path\n"
        << "  forx config [set|edit]\n"
        << "  forx doctor\n"
        << "  forx command create|delete|list [NAME] [project]\n"
        << "  forx --version\n";
}

} // namespace

int runProjectManager(int argc, char** argv) {
    if (argc < 2) return -1;
    const std::string command = argv[1];
    try {
        if (command == "init") return createProject(argc, argv);
        if (command == "install") return commandInstall(argc, argv);
        if (command == "libs") {
            if (argc < 3) throw std::runtime_error("usage: forx libs sync|path");
            const std::string action = argv[2];
            if (action == "sync") return syncLibraries(false);
            if (action == "path") { std::cout << modulesLocation().string() << '\n'; return 0; }
            throw std::runtime_error("unknown libs action: " + action);
        }
        if (command == "config") return configCommand(argc, argv);
        if (command == "doctor") return doctorCommand(argv[0]);
        if (command == "command") return commandShortcuts(argc, argv, argv[0]);
        if (command == "run" || command == "build") {
            if (argc < 3 || !findProjectRoot().empty())
                return runProjectBuild(command, argc, argv, argv[0]);
        }
        if (command == "--manager-help") { printManagerUsage(); return 0; }
        return -1;
    } catch (const std::exception& error) {
        std::cerr << "forx: " << error.what() << '\n';
        return 1;
    }
}
