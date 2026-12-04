#include <SDL.h>

#include <string>
#include <vector>

#include "ui/App.h"

int main(int argc, char** argv) {
    SDL_SetMainReady();

    dj::App app;
    if (!app.init()) return 1;

    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
    return app.run(args);
}
