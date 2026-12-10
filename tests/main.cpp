#include "Test.h"

int main(int argc, char** argv) {
    const std::string filter = argc > 1 ? argv[1] : "";
    int ran = 0;
    for (auto& c : t::registry()) {
        if (!filter.empty() && std::string(c.name).find(filter) == std::string::npos) continue;
        const int before = t::failures();
        std::printf("%-40s", c.name);
        std::fflush(stdout);
        c.fn();
        std::printf("%s\n", t::failures() == before ? "ok" : "");
        ++ran;
    }
    std::printf("\n%d tests, %d failed checks\n", ran, t::failures());
    return t::failures() ? 1 : 0;
}
