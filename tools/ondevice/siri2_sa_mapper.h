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

/* siri2_sa_mapper.h — Full iOS 10.2.1 -> iOS 6.1.4 SAObjects (AceObject) down-mapper
 * Project SkeuSE — Round 21 Delegation 2, Area A (siri2) */

#ifndef SKEUSE_SIRI2_SA_MAPPER_H
#define SKEUSE_SIRI2_SA_MAPPER_H

#include <CoreFoundation/CoreFoundation.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Exact number of ObjC classes in iOS 6.1.4 SAObjects.framework */
#define SIRI2_SA_IOS6_CLASS_COUNT 381

/* Statistics collected during a down-map pass (optional, pass NULL to ignore). */
typedef struct {
    size_t objects_seen;
    size_t passed_through;
    size_t downmapped_explicit;
    size_t downmapped_fallback;
    size_t unwrapped;
    size_t fixups_applied;
} siri2_sa_map_stats_t;

/*
 * Returns true if `class_name` is in the 381-class iOS 6.1.4 SAObjects allowlist.
 * Uses binary search over the sorted static table.
 */
bool siri2_sa_is_ios6_class(const char *class_name);

/*
 * Returns the number of classes in the compiled allowlist (must be 381).
 */
size_t siri2_sa_allowlist_count(void);

/* Down-maps an iOS 10.2.1 AceObject CFDictionaryRef (or nested structure) into
 * an iOS 6.1.4-compatible retained CFDictionaryRef. */
CFDictionaryRef siri2_sa_downmap_dict(CFDictionaryRef ace_dict,
                                      siri2_sa_map_stats_t *stats);

/* Convenience helper for wire-level binary plist AceObject payloads:
 * decodes `bplist_data`, runs siri2_sa_downmap_dict(), and re-encodes as */
CFDataRef siri2_sa_downmap_bplist(CFDataRef bplist_data,
                                  siri2_sa_map_stats_t *stats);

#ifdef __cplusplus
}
#endif

#endif /* SKEUSE_SIRI2_SA_MAPPER_H */
