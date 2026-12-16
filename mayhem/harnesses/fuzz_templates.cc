// libFuzzer harness: the Jinja (inja) templates clang-uml renders from the
// `plantuml.after` / `mermaid.after` directives of a diagram config, with the
// alias()/element()/comment() callbacks that look up elements of the diagram
// (src/common/generators/{plantuml,mermaid}/generator.h).
//
// A class diagram model is built once, from upstream's own test case
// tests/t00050/t00050.cc (embedded at build time; it includes no headers) with
// tests/t00050's template settings. Each input is one template: it replaces
// the diagram's plantuml.after and mermaid.after lists and both generators
// render the model to a string stream.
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
#include <memory>
#include <sstream>
#include <string>

namespace {
using diagram_config_t = clanguml::config::class_diagram;
using model_t = clanguml::common::generators::diagram_model_t<
    diagram_config_t>::type;
using visitor_t = clanguml::common::generators::diagram_visitor_t<
    diagram_config_t>::type;

const char *const k_source =
#include "t00050.inc"
    ;

std::unique_ptr<clanguml::config::config> g_cfg;
diagram_config_t *g_diagram = nullptr;
std::unique_ptr<model_t> g_model;

void write_file(const std::filesystem::path &p, const std::string &s)
{
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(s.data(), static_cast<std::streamsize>(s.size()));
}

template <typename Tag> void render()
{
    using generator_t = typename clanguml::common::generators::
        diagram_generator_t<diagram_config_t, Tag>::type;
    try {
        std::stringstream ss;
        ss << generator_t(*g_diagram, *g_model);
    }
    catch (std::exception &) {
    }
}
} // namespace

extern "C" int LLVMFuzzerInitialize(int *, char ***)
{
    using namespace clanguml::common::generators;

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
        "/clanguml-tpl-XXXXXX";
    if (mkdtemp(tmpl.data()) == nullptr)
        std::abort();
    const std::filesystem::path dir{tmpl};

    write_file(dir / "t00050.cc", k_source);
    write_file(dir / ".clang-uml",
        "compilation_database_dir: .\n"
        "output_directory: out\n"
        "diagrams:\n"
        "  t00050_class:\n"
        "    type: class\n"
        "    glob:\n"
        "      - t00050.cc\n"
        "    comment_parser: clang\n"
        "    include:\n"
        "      namespaces:\n"
        "        - clanguml::t00050\n"
        "    using_namespace: clanguml::t00050\n"
        "    user_data:\n"
        "      c_comment:\n"
        "        position: top\n"
        "        comment: user data comment\n");

    g_cfg = std::make_unique<clanguml::config::config>(clanguml::config::load(
        (dir / ".clang-uml").string(), true, false, true));
    g_cfg->compilation_database_dir.set(dir.string());
    g_cfg->output_directory.set((dir / "out").string());
    auto &[name, diagram] = *g_cfg->diagrams.begin();
    g_diagram = dynamic_cast<diagram_config_t *>(diagram.get());
    if (g_diagram == nullptr)
        std::abort();

    std::vector<std::string> args{
        "-std=c++20", "-fsyntax-only", "-fparse-all-comments", "-nostdinc++"};
    auto fixed = std::make_unique<clang::tooling::FixedCompilationDatabase>(
        dir.string(), args);
    clanguml::common::compilation_database db{std::move(fixed), *g_cfg, true};
    g_model = generate_diagram_model<model_t, diagram_config_t, visitor_t>(db,
        name, *g_diagram,
        std::vector<std::string>{(dir / "t00050.cc").string()}, false);
    if (!g_model)
        std::abort();
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    using namespace clanguml::common::generators;
    const std::string tpl(reinterpret_cast<const char *>(data), size);

    auto puml = g_diagram->puml();
    puml.after = {tpl};
    g_diagram->puml.set(puml);
    auto mermaid = g_diagram->mermaid();
    mermaid.after = {tpl};
    g_diagram->mermaid.set(mermaid);

    render<plantuml_generator_tag>();
    render<mermaid_generator_tag>();
    return 0;
}
