// What a report is made of, read from this headset: the logs' last lines, the system's versions, the
// names to mask, the settings you changed; and the masked bug report zip itself (the native form of
// tools/bug-report.sh: the same files, masked the same way, mask.h). GPLv3.
#ifndef MLXR_REPORT_COLLECT_H
#define MLXR_REPORT_COLLECT_H

#include <stddef.h>
#include <sys/types.h>

#include "mask.h"

typedef struct {
    char log_dir[512];     // $MLXR_LOG_DIR, else ~/Games/MoonlightXRNative
    char cfg_dir[512];     // $MLXR_CONFIG_DIR, else ~/.config/moonlight-xr
    char out_dir[512];     // $REPORT_DIR, else ~/Games/MoonlightXRNative/reports
    char home[512];        // $HOME
    char extra_names[1024];// $MLXR_EXTRA_NAMES (more names to mask, separated by colons)
} MlxrReportDirs;
void mlxr_report_dirs_from_env(MlxrReportDirs* d);

// The last `lines` lines of a file, read up to byte `end` (-1: the whole file), as tail -n does.
// Carriage returns become new lines, as Python's text mode reads them. NULL when it cannot be read.
char* mlxr_read_tail(const char* path, size_t lines, long long end);
// The first `bytes` bytes
char* mlxr_read_head(const char* path, size_t bytes);
// Lines in a text
size_t mlxr_count_lines(const char* text);

typedef struct {
    char steamos_version[64], steamos_build[64];
    char steamvr[64];
    char mesa[160];
    char gpu[160];       // the VR client's "vulkan: <device>" log line ("" when none)
    char kernel[128];
    char display[32];    // "90 Hz" from the log, "" when none
} MlxrSysInfo;
// run_vulkaninfo: ask vulkaninfo for the driver (up to 20 s, as the script does); else the driver
// comes from the installed packages, then from the log
void mlxr_sysinfo(MlxrSysInfo* s, const MlxrReportDirs* d, int run_vulkaninfo);

// The masker for this headset, with the names tools/bug-report.sh masks: this headset's host name,
// the saved PCs' names (hosts.ini, the flat launcher's Moonlight.conf, native and flatpak), extra
// names (the stream PC's), the user name and the Wi-Fi networks: ask_wifi 1, the ones iw and nmcli
// know already; 2, also nmcli's list of networks in range (it may scan, so not while streaming).
MlxrMasker* mlxr_machine_masker(const MlxrReportDirs* d, const char* more_names, int ask_wifi);

// config.ini cut to the settings you changed: numbers, on/off and fixed choices only
char* mlxr_filter_config(const char* text);

// Runs argv (looked up on PATH) with no shell; its standard output, NULL when it did not start.
// Stopped after timeout_ms.
char* mlxr_run_capture(char* const argv[], int timeout_ms);

// A zip of `n` files (names inside the zip), stored. 0, or -1 with errno.
int mlxr_zip_write(const char* path, const char* const* names, char* const* data, const size_t* sizes, int n);

// The masked bug report zip (what tools/bug-report.sh makes): <out_dir>/mlxr-report-<date>.zip.
// The path into zip_path; 0, or -1 and a reason in err.
int mlxr_bugzip_make(const MlxrReportDirs* d, char* zip_path, size_t cap, char* err, size_t ecap);

// The release version: the VERSION file beside the program or one folder up, else the version this
// program was built as
void mlxr_report_version(char* out, size_t cap);

#endif
