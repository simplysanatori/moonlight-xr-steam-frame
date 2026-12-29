// The masking of tools/bug-report.sh, in C: what leaves the headset in a report (saved or sent) has
// no addresses, names or ids in it. Each rule is a port of one line of the script's masking table,
// applied in the same order, with the same stable tokens (<ip2:lan>, <host1>, <uuid1>), so a zip made
// here and one made by the script hold the same text (tests/report/test_mask_parity.sh). GPLv3.
//
//   MlxrMasker* m = mlxr_masker_new(home);
//   mlxr_masker_add_name(m, "pc-name"); ... add_user, add_ssid
//   texts[i] = mlxr_mask_text(m, raw[i]);           pass 1, every file in name order
//   mlxr_mask_learned(m, &texts[i]);                pass 2: a host name one line gave away, masked
//                                                   everywhere (every file again)
// Text is UTF-8. Python's \w and \s are followed for ASCII and the common non-ASCII letters,
// spaces and punctuation; matching names ignores ASCII case.
#ifndef MLXR_REPORT_MASK_H
#define MLXR_REPORT_MASK_H

#include <stddef.h>

typedef struct MlxrMasker MlxrMasker;

// home: the home folder, which becomes "~" ("" or "/" for none)
MlxrMasker* mlxr_masker_new(const char* home);
void mlxr_masker_free(MlxrMasker* m);

// Names masked wherever they stand as a whole word, in any case, as <hostN> (this headset, saved
// PCs, the stream PC). Leading and trailing white space is dropped; empty ones and repeats are not
// kept. Longest first, as the script sorts them.
void mlxr_masker_add_name(MlxrMasker* m, const char* name);
// The user name: masked as a whole word, same case only, as <user>
void mlxr_masker_add_user(MlxrMasker* m, const char* user);
// A Wi-Fi network name: masked anywhere as <ssid>, inside a longer word too (three characters or more). The one
// rule that takes more than the script's, which wants a whole word
void mlxr_masker_add_ssid(MlxrMasker* m, const char* ssid);

// Pass 1 over one file's text (a new string to free, NULL when out of memory)
char* mlxr_mask_text(MlxrMasker* m, const char* text);
// Pass 2: host names the rules found (in "host <name> answers", URLs, *.local) masked everywhere
// with their token. Replaces *text (freed) with the result; 0, or -1 when out of memory (*text kept).
int mlxr_mask_learned(MlxrMasker* m, char** text);

// Both passes over a set of files, in the order given (sort them by name first, as the script
// does). Each texts[i] is replaced. 0, or -1 when out of memory.
int mlxr_mask_files(MlxrMasker* m, char** texts, int n);

#endif
