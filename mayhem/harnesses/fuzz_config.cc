// libFuzzer harness: the .clang-uml YAML configuration loader
// (clanguml::config::load, src/config/config.h) — yaml-cpp parsing, schema
// validation, the clang-uml YAML decoders, option inheritance and diagram
// templates — followed by the YAML emitter (`clang-uml --dump-config`).
//
// Inputs whose top-level YAML document is not a mapping are skipped: the
// loader's first step, has_key(doc, "__parent_path"), asserts the document is
// a map (src/config/yaml_decoders.cc), so every empty or scalar config would
// abort before any decoder runs, starting with libFuzzer's empty first input.
// Nested non-mapping nodes still reach the decoders (and their asserts).
//
// The CLANGUML_GIT_* variables are set so config::load does not shell out to
// `git`. Each input is written to <TMPDIR>/clanguml-cfg-XXXXXX/.clang-uml
// because the loader resolves relative paths against the config's directory.
#include "config/config.h"
#include "util/logging.h"

#include <spdlog/sinks/null_sink.h>
#include <spdlog/spdlog.h>
#include <yaml-cpp/yaml.h>

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
std::filesystem::path g_cfg;

void load_and_dump(const std::string &path, bool inherit, bool validate)
{
    try {
        auto cfg = clanguml::config::load(path, inherit, false, true, validate);
        YAML::Emitter out;
        out << cfg;
        (void)out.c_str();
    }
    catch (std::exception &) {
    }
}
} // namespace

extern "C" int LLVMFuzzerInitialize(int *, char ***)
{
    auto logger = std::make_shared<spdlog::logger>(
        "clanguml-logger", std::make_shared<spdlog::sinks::null_sink_mt>());
    logger->set_level(spdlog::level::off);
    spdlog::register_logger(logger);
    clanguml::logging::logger_type(clanguml::logging::logger_type_t::text);

    setenv("CLANGUML_GIT_COMMIT", "0123456789abcdef0123456789abcdef01234567", 1);
    setenv("CLANGUML_GIT_BRANCH", "master", 1);
    setenv("CLANGUML_GIT_REVISION", "0.0.0", 1);
    setenv("CLANGUML_GIT_TOPLEVEL_DIR", "/tmp", 1);

    const char *tmp = std::getenv("TMPDIR");
    std::string tmpl = std::string{(tmp != nullptr && *tmp) ? tmp : "/tmp"} +
        "/clanguml-cfg-XXXXXX";
    if (mkdtemp(tmpl.data()) == nullptr)
        std::abort();
    g_cfg = std::filesystem::path{tmpl} / ".clang-uml";
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    const std::string text(reinterpret_cast<const char *>(data), size);
    try {
        if (!YAML::Load(text).IsMap())
            return 0;
    }
    catch (std::exception &) {
        return 0;
    }

    {
        std::ofstream f(g_cfg, std::ios::binary | std::ios::trunc);
        f.write(text.data(), static_cast<std::streamsize>(text.size()));
    }

    // As the clang-uml CLI loads it (no inheritance, schema validation on)...
    load_and_dump(g_cfg.string(), false, true);
    // ...and with option inheritance and without schema validation, so the
    // decoders also see documents the schema would reject.
    load_and_dump(g_cfg.string(), true, false);
    return 0;
}
