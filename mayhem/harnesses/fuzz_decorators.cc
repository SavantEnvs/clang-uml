// libFuzzer harness: clang-uml's `@uml{...}` comment decorator parser
// (clanguml::decorators::parse, src/decorators/decorators.h), which clang-uml
// runs on every documentation comment of the analysed C++ sources.
#include "decorators/decorators.h"

#include <cstdint>
#include <exception>
#include <string>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    std::string block(reinterpret_cast<const char *>(data), size);
    try {
        auto [decorators, stripped] = clanguml::decorators::parse(block);
        (void)decorators.size();
        (void)stripped.size();
        (void)clanguml::decorators::parse(block, "plantuml");
    }
    catch (std::exception &) {
    }
    return 0;
}
