#include <windows.h>

#include "App.h"

int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE /*previousInstance*/, PWSTR /*commandLine*/, int showCommand) {
    App app;
    return app.Run(instance, showCommand);
}
