#include <grasp/json/Json.h>
#include <cassert>
#include <cstdio>
#include <cstring>

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "oom") == 0) {
        std::puts("GRASP_EXPECTED_OOM_BEGIN"); std::fflush(stdout);
        auto document = grasp::json::Document<grasp::Placement::RequireExternal>::object();
        (void)document;
        std::puts("GRASP_OOM_RETURNED"); std::fflush(stdout);
        return 90;
    }
    using Json = grasp::json::Json;
    auto document = Json::parse(R"({"array":[1,true,null],"text":"caf\u00e9"})", nullptr, false);
    assert(!document.is_discarded());
    assert(document["array"][0].get<int>() == 1);
    assert(Json::parse(document.dump(), nullptr, false) == document);
    assert(Json::parse("{invalid}", nullptr, false).is_discarded());
    assert(!Json::accept("[1,]"));
}
