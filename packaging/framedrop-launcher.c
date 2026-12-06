// Moonlight-XR-for-Frame: the FrameDrop zip's launch file. It only starts run.sh beside it.
//
// FrameDrop 1.0.37 only takes a compiled program as a Linux launch file (it skips shell scripts),
// and of those it picks the one in the shallowest folder, then the first by name. Without this
// file at the top of the zip it picked app/mlxr-cli. Built for arm64 by tools/build-framedrop-launcher.sh;
// make-framedrop-zip.py --launcher puts it at the top of the zip.
#include <errno.h>
#include <libgen.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char** argv) {
    char self[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (n <= 0) {
        fprintf(stderr, "Moonlight-XR-for-Frame: cannot find its own folder: %s\n", strerror(errno));
        return 1;
    }
    self[n] = '\0';
    char* dir = dirname(self);
    char script[PATH_MAX];
    if (snprintf(script, sizeof(script), "%s/run.sh", dir) >= (int)sizeof(script)) {
        fprintf(stderr, "Moonlight-XR-for-Frame: folder path too long\n");
        return 1;
    }
    // run.sh with sh, so a lost execute bit on it does not matter; the arguments pass through
    char* args[argc + 2];
    args[0] = "sh";
    args[1] = script;
    for (int i = 1; i < argc; i++) {
        args[i + 1] = argv[i];
    }
    args[argc + 1] = NULL;
    execv("/bin/sh", args);
    fprintf(stderr, "Moonlight-XR-for-Frame: cannot start %s: %s\n", script, strerror(errno));
    return 1;
}
