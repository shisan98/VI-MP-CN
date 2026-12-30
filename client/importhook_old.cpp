// The older vimp.asi of importhook_test: a module of that name with a hook in it.
#include <windows.h>
extern "C" __declspec(dllexport) SHORT WINAPI oldHook(int) { return 0x1234; }
