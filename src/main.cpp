#include "app_state.h"
#include "ui/update.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    int code = RunApplication(instance);
    update::LaunchInstaller();
    return code;
}
