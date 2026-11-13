// The GNU build id of an ELF file, and Sentry's debug id for it. Plain C (the flat launcher compiles it
// in too). GPLv3.
#ifndef MLXR_REPORT_ELFID_H
#define MLXR_REPORT_ELFID_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// The build id as lower-case hex into out; 0, or -1 when the file has none or cannot be read
int mlxr_elf_build_id(const char* path, char* out, size_t cap);
// Sentry's debug id for a build id: its first 16 bytes as a GUID, the first three fields byte-swapped
// ("4a3b2c1d-...") as Sentry and breakpad read an ELF build id. 0, or -1 for one shorter than 16 bytes.
int mlxr_debug_id(const char* build_id_hex, char* out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
