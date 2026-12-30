// Finder starts this small launcher inside a development bundle. Set WebKit's
// search paths before dyld loads the SwiftUI executable or any WebKit class.
#include <mach-o/dyld.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    char path[PATH_MAX], executable[PATH_MAX], frameworks[PATH_MAX];
    uint32_t size = sizeof(path);
    if (_NSGetExecutablePath(path, &size) || !realpath(path, executable))
        return 78;
    char *leaf = strrchr(executable, '/');
    if (!leaf || !argc)
        return 78;
    *leaf = '\0';
    if (snprintf(path, sizeof(path), "%s/../Frameworks", executable) >= (int)sizeof(path)
        || !realpath(path, frameworks)
        || strlcat(executable, "/SummitBrowser", sizeof(executable)) >= sizeof(executable))
        return 78;

    if (setenv("DYLD_FRAMEWORK_PATH", frameworks, 1)
        || setenv("DYLD_LIBRARY_PATH", frameworks, 1)
        || setenv("__XPC_DYLD_FRAMEWORK_PATH", frameworks, 1)
        || setenv("__XPC_DYLD_LIBRARY_PATH", frameworks, 1)
        || setenv("WEBKIT_UNSET_DYLD_FRAMEWORK_PATH", "YES", 1))
        return 78;
    argv[0] = executable;
    execv(executable, argv);
    perror("SummitBrowser");
    return 78;
}
