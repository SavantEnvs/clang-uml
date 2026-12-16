// libFuzzer harness: a C++ translation unit (the fuzz input) -> clang-uml
// diagram model (class / sequence / package, picked by CLANGUML_FUZZ_DIAGRAM at
// compile time) -> every generator (PlantUML, Mermaid, JSON, GraphML).
//
// This is the same path the clang-uml CLI takes for each diagram in a
// .clang-uml config: config::load() -> compilation database ->
// generate_diagram_model<> -> diagram_generator_t<>.
//
// Per-input state: the source file and the config are rewritten and reloaded
// for every input, and the model is built from scratch. The only state kept
// across inputs is the scratch directory and the (silenced) spdlog logger.
#include "common/compilation_database.h"
#include "common/generators/generators.h"
#include "config/config.h"
#include "util/logging.h"

#include <clang/Tooling/CompilationDatabase.h>
#include <spdlog/sinks/null_sink.h>
#include <spdlog/spdlog.h>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <unistd.h>

#ifndef CLANGUML_FUZZ_DIAGRAM
#error "define CLANGUML_FUZZ_DIAGRAM to class, sequence or package"
#endif

#define CLANGUML_STR2(x) #x
#define CLANGUML_STR(x) CLANGUML_STR2(x)
#define CLANGUML_CONFIG_T2(x) clanguml::config::x##_diagram
#define CLANGUML_CONFIG_T(x) CLANGUML_CONFIG_T2(x)

namespace {
std::filesystem::path g_dir;

const char *diagram_extra()
{
    const std::string type = CLANGUML_STR(CLANGUML_FUZZ_DIAGRAM);
    if (type == "sequence")
        // Start the sequence diagram from every function in the input.
        return "    from:\n      - function:\n          r: '.*'\n";
    if (type == "package")
        return "    package_type: namespace\n";
    return "    generate_packages: true\n";
}

void write_file(const std::filesystem::path &p, const char *data, size_t size)
{
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(data, static_cast<std::streamsize>(size));
}

template <typename Config, typename Tag, typename Model>
void render(Config &cfg, Model &model)
{
    using generator_t =
        typename clanguml::common::generators::diagram_generator_t<Config,
            Tag>::type;
    if constexpr (!std::is_same_v<generator_t,
                      clanguml::common::generators::not_supported>) {
        std::stringstream ss;
        ss << generator_t(cfg, model);
    }
}

template <typename Config> void run(clanguml::config::config &cfg)
{
    using namespace clanguml::common::generators;
    using model_t = typename diagram_model_t<Config>::type;
    using visitor_t = typename diagram_visitor_t<Config>::type;

    for (auto &[name, diagram] : cfg.diagrams) {
        auto *dcfg = dynamic_cast<Config *>(diagram.get());
        if (dcfg == nullptr)
            continue;

        std::vector<std::string> args{"-std=c++20",
            "-fsyntax-only", "-fparse-all-comments", "-nostdinc++"};
        auto fixed = std::make_unique<clang::tooling::FixedCompilationDatabase>(
            g_dir.string(), args);
        clanguml::common::compilation_database db{std::move(fixed), cfg, true};

        auto model = generate_diagram_model<model_t, Config, visitor_t>(db,
            name, *dcfg, std::vector<std::string>{(g_dir / "fuzz.cc").string()},
            false);
        if (!model)
            continue;

        render<Config, plantuml_generator_tag>(*dcfg, *model);
        render<Config, mermaid_generator_tag>(*dcfg, *model);
        render<Config, json_generator_tag>(*dcfg, *model);
        render<Config, graphml_generator_tag>(*dcfg, *model);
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

    // Fixed git metadata, so config::load does not shell out to `git`.
    setenv("CLANGUML_GIT_COMMIT", "0123456789abcdef0123456789abcdef01234567", 1);
    setenv("CLANGUML_GIT_BRANCH", "master", 1);
    setenv("CLANGUML_GIT_REVISION", "0.0.0", 1);
    setenv("CLANGUML_GIT_TOPLEVEL_DIR", "/tmp", 1);

    const char *tmp = std::getenv("TMPDIR");
    std::string tmpl = std::string{(tmp != nullptr && *tmp) ? tmp : "/tmp"} +
        "/clanguml-fuzz-XXXXXX";
    if (mkdtemp(tmpl.data()) == nullptr)
        std::abort();
    g_dir = tmpl;

    const std::string cfg = std::string{"compilation_database_dir: .\n"
                                        "output_directory: out\n"
                                        "diagrams:\n"
                                        "  fuzz_diagram:\n"
                                        "    type: " CLANGUML_STR(
                                            CLANGUML_FUZZ_DIAGRAM) "\n"
                                                                   "    glob:\n"
                                                                   "      - "
                                                                   "fuzz.cc\n"} +
        diagram_extra();
    write_file(g_dir / ".clang-uml", cfg.data(), cfg.size());
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    write_file(g_dir / "fuzz.cc", reinterpret_cast<const char *>(data), size);

    try {
        auto cfg = clanguml::config::load(
            (g_dir / ".clang-uml").string(), true, false, true);
        cfg.compilation_database_dir.set(g_dir.string());
        cfg.output_directory.set((g_dir / "out").string());
        run<CLANGUML_CONFIG_T(CLANGUML_FUZZ_DIAGRAM)>(cfg);
    }
    catch (clanguml::error::config_schema_error &e) {
        if (std::getenv("CLANGUML_FUZZ_DEBUG"))
            clanguml::error::print(std::cerr, e, clanguml::logging::logger_type_t::text);
    }
    catch (std::exception &e) {
        if (std::getenv("CLANGUML_FUZZ_DEBUG"))
            fprintf(stderr, "EXC: %s\n", e.what());
    }
    return 0;
}
