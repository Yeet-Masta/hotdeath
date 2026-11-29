// Hot Death Uno Redux for Windows and Linux.
#include "app.hpp"

#include <cstdio>
#include <exception>

int main() {
    try {
        hd::ui::App app;
        app.run();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "hotdeath: %s\n", e.what());
        return 1;
    }
    return 0;
}
