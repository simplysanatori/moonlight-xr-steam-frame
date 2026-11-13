// See elfid.h. GPLv3.
#include "elfid.h"

#include <elf.h>
#include <stdio.h>
#include <string.h>

int mlxr_elf_build_id(const char* path, char* out, size_t cap) {
    if (cap) out[0] = 0;
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
    Elf64_Ehdr eh;
    int rc = -1;
    if (fread(&eh, sizeof eh, 1, f) != 1 || memcmp(eh.e_ident, ELFMAG, SELFMAG) != 0 || eh.e_ident[EI_CLASS] != ELFCLASS64 ||
        eh.e_phentsize != sizeof(Elf64_Phdr)) {
        fclose(f);
        return -1;
    }
    for (int i = 0; i < eh.e_phnum && rc != 0; i++) {
        Elf64_Phdr ph;
        if (fseek(f, (long)(eh.e_phoff + (Elf64_Off)i * sizeof ph), SEEK_SET) != 0 || fread(&ph, sizeof ph, 1, f) != 1) break;
        if (ph.p_type != PT_NOTE || ph.p_filesz > 65536) continue;
        unsigned char buf[65536];
        if (fseek(f, (long)ph.p_offset, SEEK_SET) != 0 || fread(buf, 1, ph.p_filesz, f) != ph.p_filesz) continue;
        size_t off = 0;
        while (off + sizeof(Elf64_Nhdr) <= ph.p_filesz) {
            Elf64_Nhdr nh;
            memcpy(&nh, buf + off, sizeof nh);
            size_t name_at = off + sizeof nh, desc_at = name_at + ((nh.n_namesz + 3u) & ~3u);
            size_t next = desc_at + ((nh.n_descsz + 3u) & ~3u);
            if (next > ph.p_filesz || desc_at + nh.n_descsz > ph.p_filesz) break;
            if (nh.n_type == NT_GNU_BUILD_ID && nh.n_namesz == 4 && memcmp(buf + name_at, "GNU", 4) == 0 && nh.n_descsz > 0 &&
                cap > (size_t)nh.n_descsz * 2) {
                for (unsigned k = 0; k < nh.n_descsz; k++) sprintf(out + 2 * k, "%02x", buf[desc_at + k]);
                rc = 0;
                break;
            }
            off = next;
        }
    }
    fclose(f);
    return rc;
}

int mlxr_debug_id(const char* hex, char* out, size_t cap) {
    if (cap < 37 || strlen(hex) < 32) return -1;
    static const int order[16] = { 3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15 };
    size_t o = 0;
    for (int i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out[o++] = '-';
        out[o++] = hex[order[i] * 2];
        out[o++] = hex[order[i] * 2 + 1];
    }
    out[o] = 0;
    return 0;
}
