/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/* SpringBoard: LBGetApplicationDocumentUsageInformation (tap X on an icon) never calls its completion block here and the
 * caller waits on a semaphore forever. Call the block immediately with a nil result. Off switch: /private/var/tmp/skeuse_no_sbfix.
 */
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <stdlib.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
extern const char *getprogname(void);

struct sk_blk { void *isa; int flags; int reserved; void (*invoke)(void *, void *, void *); };

static void my_LBGetApplicationDocumentUsageInformation(void *app, void *queue, void *block) {
    (void)app; (void)queue;
    if (block) {
        struct sk_blk *b = (struct sk_blk *)block;
        b->invoke(block, NULL, NULL);
    }
}

__attribute__((constructor))
static void skeuse_sbfix_init(void) {
    const char *n = getprogname();
    if (!n || strcmp(n, "SpringBoard") != 0 || access("/private/var/tmp/skeuse_no_sbfix", F_OK) == 0)
        return;
    const struct mach_header *(*fn_hdr)(uint32_t) =
        (const struct mach_header *(*)(uint32_t))dlsym(RTLD_DEFAULT, "_dyld_get_image_header");
    intptr_t (*fn_slide)(uint32_t) =
        (intptr_t (*)(uint32_t))dlsym(RTLD_DEFAULT, "_dyld_get_image_vmaddr_slide");
    if (!fn_hdr || !fn_slide) return;
    const struct mach_header *mh = fn_hdr(0);
    intptr_t slide = fn_slide(0);
    if (!mh || mh->magic != MH_MAGIC) return;

    const struct segment_command *linkedit = NULL, *data_seg = NULL;
    const struct symtab_command *symtab = NULL;
    const struct dysymtab_command *dysymtab = NULL;
    const uint8_t *p = (const uint8_t *)(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++) {
        const struct load_command *lc = (const struct load_command *)p;
        if (lc->cmd == LC_SEGMENT) {
            const struct segment_command *sg = (const struct segment_command *)lc;
            if (!strcmp(sg->segname, SEG_LINKEDIT)) linkedit = sg;
            else if (!strcmp(sg->segname, SEG_DATA)) data_seg = sg;
        } else if (lc->cmd == LC_SYMTAB) symtab = (const struct symtab_command *)lc;
        else if (lc->cmd == LC_DYSYMTAB) dysymtab = (const struct dysymtab_command *)lc;
        p += lc->cmdsize;
    }
    if (!linkedit || !data_seg || !symtab || !dysymtab) return;
    uintptr_t le_base = (uintptr_t)slide + linkedit->vmaddr - linkedit->fileoff;
    const struct nlist *syms = (const struct nlist *)(le_base + symtab->symoff);
    const char *strs = (const char *)(le_base + symtab->stroff);
    const uint32_t *ind = (const uint32_t *)(le_base + dysymtab->indirectsymoff);

    const struct section *sects = (const struct section *)(data_seg + 1);
    for (uint32_t i = 0; i < data_seg->nsects; i++) {
        uint32_t t = sects[i].flags & SECTION_TYPE;
        if (t != S_LAZY_SYMBOL_POINTERS && t != S_NON_LAZY_SYMBOL_POINTERS) continue;
        void **ptrs = (void **)((uintptr_t)slide + sects[i].addr);
        uint32_t cnt = sects[i].size / sizeof(void *);
        uint32_t base = sects[i].reserved1;
        for (uint32_t j = 0; j < cnt; j++) {
            uint32_t idx = ind[base + j];
            if (idx == INDIRECT_SYMBOL_ABS || idx == INDIRECT_SYMBOL_LOCAL || idx >= symtab->nsyms) continue;
            const char *name = strs + syms[idx].n_un.n_strx;
            if (!strcmp(name, "_LBGetApplicationDocumentUsageInformation"))
                ptrs[j] = (void *)my_LBGetApplicationDocumentUsageInformation;
        }
    }
}
