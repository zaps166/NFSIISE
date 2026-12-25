#include "app/config.hpp"
#include "app/wrapper.hpp"
#include "win32/path.hpp"

#include <SDL3/SDL_main.h>

extern "C" void nfs2seEntrypoint();

int main(int, char**)
{
    nfs::win32::initializePaths();
    nfs::app::loadConfig();
    nfs2seEntrypoint();
    /* Normal exit terminates through ExitProcess_wrap(); an unexpected return
     * still exits through ExitProcess so detached guest threads cannot observe
     * C++ static destruction. */
    nfs::app::exitProcess(0);
}
