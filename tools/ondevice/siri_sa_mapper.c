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

/* siri_sa_mapper.c — iOS 10.2.1 -> iOS 6.1.4 SAObjects (AceObject) down-mapper
 * Project SkeuSE — Area 1 (Siri Bridge, Stage 2) */

#include "siri_sa_mapper.h"

#include <stdlib.h>
#include <string.h>

/* Sorted table of all 381 iOS 6.1.4 SAObjects ObjC class names */
static const char *const kIOS6SAObjectsAllowlist[] = {
#include "siri_sa_allowlist.inc"
};

#define ALLOWLIST_LEN (sizeof(kIOS6SAObjectsAllowlist) / sizeof(kIOS6SAObjectsAllowlist[0]))

static int cmp_cstr(const void *key, const void *elem) {
    const char *k = (const char *)key;
    const char *const *e = (const char *const *)elem;
    return strcmp(k, *e);
}

bool siri_sa_is_ios6_class(const char *class_name) {
    if (!class_name || class_name[0] == '\0') {
        return false;
    }
    return bsearch(class_name,
                   kIOS6SAObjectsAllowlist,
                   ALLOWLIST_LEN,
                   sizeof(kIOS6SAObjectsAllowlist[0]),
                   cmp_cstr) != NULL;
}

size_t siri_sa_allowlist_count(void) {
    return ALLOWLIST_LEN;
}

/* --- CoreFoundation helpers --- */

static CFStringRef cfstr(const char *s) {
    return CFStringCreateWithCString(kCFAllocatorDefault, s, kCFStringEncodingUTF8);
}

static bool cfstr_to_cstr(CFTypeRef val, char *buf, size_t buf_sz) {
    if (!val || CFGetTypeID(val) != CFStringGetTypeID() || !buf || buf_sz == 0) {
        return false;
    }
    return CFStringGetCString((CFStringRef)val, buf, (CFIndex)buf_sz, kCFStringEncodingUTF8);
}

static CFTypeRef dict_get_cstr_key(CFDictionaryRef d, const char *key) {
    if (!d || !key) return NULL;
    CFStringRef k = cfstr(key);
    if (!k) return NULL;
    CFTypeRef v = CFDictionaryGetValue(d, k);
    CFRelease(k);
    return v;
}

static void dict_set_cstr_key(CFMutableDictionaryRef d, const char *key, CFTypeRef val) {
    if (!d || !key || !val) return;
    CFStringRef k = cfstr(key);
    if (!k) return;
    CFDictionarySetValue(d, k, val);
    CFRelease(k);
}

static void dict_set_cstr_val(CFMutableDictionaryRef d, const char *key, const char *val) {
    if (!d || !key || !val) return;
    CFStringRef v = cfstr(val);
    if (!v) return;
    dict_set_cstr_key(d, key, v);
    CFRelease(v);
}

static void copy_if_present(CFDictionaryRef src, CFMutableDictionaryRef dst, const char *key) {
    CFTypeRef v = dict_get_cstr_key(src, key);
    if (v) {
        dict_set_cstr_key(dst, key, v);
    }
}

/* Recursively collect human-readable text snippets from an arbitrary CF object. */
static void collect_readable_text(CFTypeRef obj, CFMutableStringRef out, int depth) {
    if (!obj || !out || depth > 8 || CFStringGetLength(out) > 1024) {
        return;
    }
    CFTypeID tid = CFGetTypeID(obj);
    if (tid == CFStringGetTypeID()) {
        CFStringRef s = (CFStringRef)obj;
        if (CFStringGetLength(s) > 0) {
            if (CFStringGetLength(out) > 0) {
                CFStringAppendCString(out, " ", kCFStringEncodingUTF8);
            }
            CFStringAppend(out, s);
        }
        return;
    }
    if (tid == CFArrayGetTypeID()) {
        CFArrayRef arr = (CFArrayRef)obj;
        CFIndex n = CFArrayGetCount(arr);
        for (CFIndex i = 0; i < n && CFStringGetLength(out) <= 1024; i++) {
            collect_readable_text(CFArrayGetValueAtIndex(arr, i), out, depth + 1);
        }
        return;
    }
    if (tid == CFDictionaryGetTypeID()) {
        CFDictionaryRef d = (CFDictionaryRef)obj;
        static const char *const kTextKeys[] = {
            "speakableText", "text", "dialogText", "answer", "speakableAnswer",
            "title", "subtitle", "summaryTitle", "name", "label", "synopsis",
            "primaryText", "secondaryText", "headerText", "footerText"
        };
        for (size_t i = 0; i < sizeof(kTextKeys) / sizeof(kTextKeys[0]); i++) {
            CFTypeRef v = dict_get_cstr_key(d, kTextKeys[i]);
            if (v && CFGetTypeID(v) == CFStringGetTypeID()) {
                collect_readable_text(v, out, depth + 1);
            }
        }
        static const char *const kNestedKeys[] = {
            "templateItems", "directAnswer", "structuredAnswers",
            "answers", "items", "lines", "sections", "answerPropertyGroups"
        };
        for (size_t i = 0; i < sizeof(kNestedKeys) / sizeof(kNestedKeys[0]); i++) {
            CFTypeRef v = dict_get_cstr_key(d, kNestedKeys[i]);
            if (v) {
                collect_readable_text(v, out, depth + 1);
            }
        }
    }
}

static CFMutableDictionaryRef make_utterance_view(CFDictionaryRef src,
                                                  const char *fallback_cls) {
    CFMutableDictionaryRef out = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!out) return NULL;

    dict_set_cstr_val(out, "$class", "SAUIAssistantUtteranceView");
    dict_set_cstr_val(out, "$group", "com.apple.ace.assistant");
    copy_if_present(src, out, "aceId");
    copy_if_present(src, out, "refId");
    copy_if_present(src, out, "viewId");
    copy_if_present(src, out, "dialogIdentifier");
    copy_if_present(src, out, "listenAfterSpeaking");

    CFTypeRef txt = dict_get_cstr_key(src, "text");
    CFTypeRef spk = dict_get_cstr_key(src, "speakableText");

    if (txt && CFGetTypeID(txt) == CFStringGetTypeID() &&
        CFStringGetLength((CFStringRef)txt) > 0) {
        dict_set_cstr_key(out, "text", txt);
        if (spk && CFGetTypeID(spk) == CFStringGetTypeID() &&
            CFStringGetLength((CFStringRef)spk) > 0) {
            dict_set_cstr_key(out, "speakableText", spk);
        } else {
            dict_set_cstr_key(out, "speakableText", txt);
        }
        return out;
    }

    CFMutableStringRef extracted = CFStringCreateMutable(kCFAllocatorDefault, 0);
    if (extracted) {
        collect_readable_text(src, extracted, 0);
        if (CFStringGetLength(extracted) == 0) {
            CFStringAppendCString(extracted,
                                  fallback_cls ? fallback_cls : "Siri response",
                                  kCFStringEncodingUTF8);
        }
        dict_set_cstr_key(out, "text", extracted);
        if (spk && CFGetTypeID(spk) == CFStringGetTypeID() &&
            CFStringGetLength((CFStringRef)spk) > 0) {
            dict_set_cstr_key(out, "speakableText", spk);
        } else {
            dict_set_cstr_key(out, "speakableText", extracted);
        }
        CFRelease(extracted);
    }
    return out;
}

static CFMutableDictionaryRef make_answer_line(CFStringRef text) {
    CFMutableDictionaryRef line = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!line) return NULL;
    dict_set_cstr_val(line, "$class", "SAAnswerObjectLine");
    dict_set_cstr_val(line, "$group", "com.apple.ace.answer");
    if (text) {
        dict_set_cstr_key(line, "text", text);
    }
    return line;
}

static CFMutableDictionaryRef make_answer_object(CFStringRef title, CFArrayRef lines) {
    CFMutableDictionaryRef obj = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!obj) return NULL;
    dict_set_cstr_val(obj, "$class", "SAAnswerObject");
    dict_set_cstr_val(obj, "$group", "com.apple.ace.answer");
    if (title) {
        dict_set_cstr_key(obj, "title", title);
    }
    if (lines) {
        dict_set_cstr_key(obj, "lines", lines);
    }
    return obj;
}

static CFMutableDictionaryRef downmap_answer_domain_object(CFDictionaryRef src) {
    CFMutableArrayRef lines = CFArrayCreateMutable(
        kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
    CFStringRef title = NULL;

    CFTypeRef da = dict_get_cstr_key(src, "directAnswer");
    if (da && CFGetTypeID(da) == CFDictionaryGetTypeID()) {
        CFTypeRef ans = dict_get_cstr_key((CFDictionaryRef)da, "answer");
        if (!ans) ans = dict_get_cstr_key((CFDictionaryRef)da, "speakableAnswer");
        if (ans && CFGetTypeID(ans) == CFStringGetTypeID()) {
            CFMutableDictionaryRef ln = make_answer_line((CFStringRef)ans);
            if (ln) {
                CFArrayAppendValue(lines, ln);
                CFRelease(ln);
            }
        }
    }

    CFTypeRef sa = dict_get_cstr_key(src, "structuredAnswers");
    if (sa && CFGetTypeID(sa) == CFArrayGetTypeID()) {
        CFArrayRef arr = (CFArrayRef)sa;
        CFIndex n = CFArrayGetCount(arr);
        for (CFIndex i = 0; i < n; i++) {
            CFTypeRef elem = CFArrayGetValueAtIndex(arr, i);
            if (!elem || CFGetTypeID(elem) != CFDictionaryGetTypeID()) continue;
            CFDictionaryRef sd = (CFDictionaryRef)elem;
            CFTypeRef st = dict_get_cstr_key(sd, "title");
            if (!title && st && CFGetTypeID(st) == CFStringGetTypeID()) {
                title = (CFStringRef)st;
            }
            CFTypeRef stxt = dict_get_cstr_key(sd, "text");
            if (stxt && CFGetTypeID(stxt) == CFStringGetTypeID()) {
                CFMutableDictionaryRef ln = make_answer_line((CFStringRef)stxt);
                if (ln) {
                    CFArrayAppendValue(lines, ln);
                    CFRelease(ln);
                }
            }
        }
    }

    if (!title) {
        CFTypeRef t = dict_get_cstr_key(src, "title");
        if (t && CFGetTypeID(t) == CFStringGetTypeID()) {
            title = (CFStringRef)t;
        }
    }

    if (CFArrayGetCount(lines) == 0) {
        CFMutableStringRef fallback = CFStringCreateMutable(kCFAllocatorDefault, 0);
        if (fallback) {
            collect_readable_text(src, fallback, 0);
            if (CFStringGetLength(fallback) > 0) {
                CFMutableDictionaryRef ln = make_answer_line(fallback);
                if (ln) {
                    CFArrayAppendValue(lines, ln);
                    CFRelease(ln);
                }
            }
            CFRelease(fallback);
        }
    }

    CFMutableDictionaryRef obj = make_answer_object(title, lines);
    CFRelease(lines);
    return obj;
}

/* Forward declaration for recursive sanitization */
static CFTypeRef downmap_value(CFTypeRef val, siri_sa_map_stats_t *stats, int depth);

typedef struct {
    CFMutableDictionaryRef dst;
    siri_sa_map_stats_t *stats;
    int depth;
} copy_ctx_t;

static void copy_and_downmap_entry(const void *key, const void *value, void *context) {
    copy_ctx_t *ctx = (copy_ctx_t *)context;
    CFTypeRef mapped = downmap_value((CFTypeRef)value, ctx->stats, ctx->depth + 1);
    if (mapped) {
        CFDictionarySetValue(ctx->dst, key, mapped);
        CFRelease(mapped);
    }
}

static CFMutableDictionaryRef clone_dict_recursive(CFDictionaryRef src,
                                                   siri_sa_map_stats_t *stats,
                                                   int depth) {
    CFMutableDictionaryRef dst = CFDictionaryCreateMutable(
        kCFAllocatorDefault, CFDictionaryGetCount(src),
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!dst) return NULL;
    copy_ctx_t ctx = { dst, stats, depth };
    CFDictionaryApplyFunction(src, copy_and_downmap_entry, &ctx);
    return dst;
}

static CFDictionaryRef downmap_dict_internal(CFDictionaryRef src,
                                             siri_sa_map_stats_t *stats,
                                             int depth) {
    if (!src) return NULL;
    if (depth > 32) {
        CFRetain(src);
        return src;
    }

    char cls[128] = {0};
    CFTypeRef cls_val = dict_get_cstr_key(src, "$class");
    bool has_class = cfstr_to_cstr(cls_val, cls, sizeof(cls));

    if (!has_class) {
        /* Plain dictionary (not an AceObject) — still sanitize nested values. */
        return clone_dict_recursive(src, stats, depth);
    }

    if (stats) stats->objects_seen++;

    /* 1. Fast path: class is in the 381-class iOS 6.1.4 SAObjects allowlist. */
    if (siri_sa_is_ios6_class(cls)) {
        if (stats) stats->passed_through++;
        CFMutableDictionaryRef out = clone_dict_recursive(src, stats, depth);
        if (!out) return NULL;

        /* Property compatibility fixups from r20_siri.md §1.3 */
        if (strcmp(cls, "SASmsSearch") == 0) {
            if (!dict_get_cstr_key(out, "recipient")) {
                CFTypeRef recs = dict_get_cstr_key(out, "recipients");
                if (recs && CFGetTypeID(recs) == CFArrayGetTypeID() &&
                    CFArrayGetCount((CFArrayRef)recs) > 0) {
                    dict_set_cstr_key(out, "recipient",
                                      CFArrayGetValueAtIndex((CFArrayRef)recs, 0));
                }
            }
            if (!dict_get_cstr_key(out, "sender")) {
                CFTypeRef snds = dict_get_cstr_key(out, "senders");
                if (snds && CFGetTypeID(snds) == CFArrayGetTypeID() &&
                    CFArrayGetCount((CFArrayRef)snds) > 0) {
                    dict_set_cstr_key(out, "sender",
                                      CFArrayGetValueAtIndex((CFArrayRef)snds, 0));
                }
            }
        }
        return out;
    }

    /* 2. Explicit iOS 10-only class down-mappers (r20_siri.md §1.3) */

    /* Weather: SAWeatherTVObject -> SAWeatherObject */
    if (strcmp(cls, "SAWeatherTVObject") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef out = clone_dict_recursive(src, stats, depth);
        if (!out) return NULL;
        dict_set_cstr_val(out, "$class", "SAWeatherObject");
        dict_set_cstr_val(out, "$group", "com.apple.ace.weather");
        return out;
    }

    /* Weather: SAWeatherAirQualitySnippet -> SAUIAssistantUtteranceView */
    if (strcmp(cls, "SAWeatherAirQualitySnippet") == 0) {
        if (stats) stats->downmapped_explicit++;
        return make_utterance_view(src, "Weather Air Quality");
    }

    /* Timer wrappers: unwrap timerAction */
    if (strcmp(cls, "SATimerShowTimerAndPerformAction") == 0 ||
        strcmp(cls, "SATimerShowAndPerformTimerAction") == 0) {
        CFTypeRef inner = dict_get_cstr_key(src, "timerAction");
        if (inner && CFGetTypeID(inner) == CFDictionaryGetTypeID()) {
            if (stats) stats->unwrapped++;
            return downmap_dict_internal((CFDictionaryRef)inner, stats, depth + 1);
        }
        if (stats) stats->downmapped_explicit++;
        return make_utterance_view(src, "Timer");
    }

    /* Alarm wrappers: unwrap alarmAction */
    if (strcmp(cls, "SAAlarmShowAlarmAndPerformAction") == 0 ||
        strcmp(cls, "SAAlarmShowAndPerformAlarmAction") == 0) {
        CFTypeRef inner = dict_get_cstr_key(src, "alarmAction");
        if (inner && CFGetTypeID(inner) == CFDictionaryGetTypeID()) {
            if (stats) stats->unwrapped++;
            return downmap_dict_internal((CFDictionaryRef)inner, stats, depth + 1);
        }
        if (stats) stats->downmapped_explicit++;
        return make_utterance_view(src, "Alarm");
    }

    /* Phone: SAPhoneCallEmergencySnippet -> SAPhoneCallSnippet */
    if (strcmp(cls, "SAPhoneCallEmergencySnippet") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef out = clone_dict_recursive(src, stats, depth);
        if (!out) return NULL;
        dict_set_cstr_val(out, "$class", "SAPhoneCallSnippet");
        dict_set_cstr_val(out, "$group", "com.apple.ace.phone");
        return out;
    }

    /* Answers: SAAnswerDomainObjectSnippet -> SAAnswerSnippet */
    if (strcmp(cls, "SAAnswerDomainObjectSnippet") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef out = CFDictionaryCreateMutable(
            kCFAllocatorDefault, 0,
            &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        if (!out) return NULL;
        dict_set_cstr_val(out, "$class", "SAAnswerSnippet");
        dict_set_cstr_val(out, "$group", "com.apple.ace.answer");
        copy_if_present(src, out, "aceId");
        copy_if_present(src, out, "refId");
        copy_if_present(src, out, "viewId");

        CFTypeRef punch = dict_get_cstr_key(src, "answerPunchOut");
        if (punch && CFGetTypeID(punch) == CFDictionaryGetTypeID()) {
            CFDictionaryRef mp = downmap_dict_internal((CFDictionaryRef)punch, stats, depth + 1);
            if (mp) {
                dict_set_cstr_key(out, "answerPunchOut", mp);
                CFRelease(mp);
            }
        }

        CFMutableArrayRef mapped_answers = CFArrayCreateMutable(
            kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
        CFTypeRef answers = dict_get_cstr_key(src, "answers");
        if (answers && CFGetTypeID(answers) == CFArrayGetTypeID()) {
            CFArrayRef arr = (CFArrayRef)answers;
            CFIndex n = CFArrayGetCount(arr);
            for (CFIndex i = 0; i < n; i++) {
                CFTypeRef elem = CFArrayGetValueAtIndex(arr, i);
                if (elem && CFGetTypeID(elem) == CFDictionaryGetTypeID()) {
                    CFMutableDictionaryRef ao = downmap_answer_domain_object((CFDictionaryRef)elem);
                    if (ao) {
                        CFArrayAppendValue(mapped_answers, ao);
                        CFRelease(ao);
                    }
                }
            }
        }
        dict_set_cstr_key(out, "answers", mapped_answers);
        CFRelease(mapped_answers);
        return out;
    }

    /* Answers: standalone SAAnswerDomainObject / SAAnswerDirectAnswer -> SAAnswerObject */
    if (strcmp(cls, "SAAnswerDomainObject") == 0 ||
        strcmp(cls, "SAAnswerDirectAnswer") == 0) {
        if (stats) stats->downmapped_explicit++;
        return downmap_answer_domain_object(src);
    }

    /* LocalSearch: SALocalSearchShowPlaceDetails / SALocalSearchMapItemList */
    if (strcmp(cls, "SALocalSearchShowPlaceDetails") == 0 ||
        strcmp(cls, "SALocalSearchMapItemList") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFTypeRef items = dict_get_cstr_key(src, "items");
        if (!items) items = dict_get_cstr_key(src, "mapItems");
        if (items && CFGetTypeID(items) == CFArrayGetTypeID()) {
            CFMutableDictionaryRef out = CFDictionaryCreateMutable(
                kCFAllocatorDefault, 0,
                &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
            if (!out) return NULL;
            dict_set_cstr_val(out, "$class", "SALocalSearchMapItemSnippet");
            dict_set_cstr_val(out, "$group", "com.apple.ace.localsearch");
            copy_if_present(src, out, "aceId");
            copy_if_present(src, out, "refId");
            copy_if_present(src, out, "viewId");
            CFTypeRef mapped_items = downmap_value(items, stats, depth + 1);
            if (mapped_items) {
                dict_set_cstr_key(out, "items", mapped_items);
                CFRelease(mapped_items);
            }
            return out;
        }
        return make_utterance_view(src, "Local Search");
    }

    /* Movies: SAMovieV2MovieDetailSnippet -> SAMovieMovieSnippet */
    if (strcmp(cls, "SAMovieV2MovieDetailSnippet") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef movie = CFDictionaryCreateMutable(
            kCFAllocatorDefault, 0,
            &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFMutableDictionaryRef out = CFDictionaryCreateMutable(
            kCFAllocatorDefault, 0,
            &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        if (!movie || !out) {
            if (movie) CFRelease(movie);
            if (out) CFRelease(out);
            return NULL;
        }
        dict_set_cstr_val(movie, "$class", "SAMovieMovie");
        dict_set_cstr_val(movie, "$group", "com.apple.ace.movie");
        copy_if_present(src, movie, "name");
        copy_if_present(src, movie, "rating");
        copy_if_present(src, movie, "runtimeInMinutes");
        copy_if_present(src, movie, "theatricalReleaseDate");
        copy_if_present(src, movie, "synopsis");

        dict_set_cstr_val(out, "$class", "SAMovieMovieSnippet");
        dict_set_cstr_val(out, "$group", "com.apple.ace.movie");
        copy_if_present(src, out, "aceId");
        copy_if_present(src, out, "refId");
        copy_if_present(src, out, "viewId");
        dict_set_cstr_key(out, "movie", movie);
        CFRelease(movie);
        return out;
    }

    /* Movies: SAMovieV2MovieListSnippet -> SAAnswerSnippet or utterance */
    if (strcmp(cls, "SAMovieV2MovieListSnippet") == 0) {
        if (stats) stats->downmapped_explicit++;
        return make_utterance_view(src, "Movies");
    }

    /* Core UI (10-only): templated/attribution/hint/tip/JSON snippets -> utterance */
    if (strcmp(cls, "SAUITemplateTemplatedSnippet") == 0 ||
        strcmp(cls, "SAUIAttributionSnippet") == 0 ||
        strcmp(cls, "SAUIAssistantHintView") == 0 ||
        strcmp(cls, "SAUIAssistantTipView") == 0 ||
        strcmp(cls, "SAUISiriSearchJSONSnippet") == 0) {
        if (stats) stats->downmapped_explicit++;
        return make_utterance_view(src, cls);
    }

    /* 3. Safe generic fallback for ANY other iOS 7-10 class */
    if (stats) stats->downmapped_fallback++;
    return make_utterance_view(src, cls);
}

static CFTypeRef downmap_value(CFTypeRef val, siri_sa_map_stats_t *stats, int depth) {
    if (!val) return NULL;
    CFTypeID tid = CFGetTypeID(val);
    if (tid == CFDictionaryGetTypeID()) {
        return downmap_dict_internal((CFDictionaryRef)val, stats, depth);
    }
    if (tid == CFArrayGetTypeID()) {
        CFArrayRef arr = (CFArrayRef)val;
        CFIndex n = CFArrayGetCount(arr);
        CFMutableArrayRef out = CFArrayCreateMutable(
            kCFAllocatorDefault, n, &kCFTypeArrayCallBacks);
        if (!out) return NULL;
        for (CFIndex i = 0; i < n; i++) {
            CFTypeRef elem = CFArrayGetValueAtIndex(arr, i);
            CFTypeRef mapped = downmap_value(elem, stats, depth + 1);
            if (mapped) {
                CFArrayAppendValue(out, mapped);
                CFRelease(mapped);
            }
        }
        return out;
    }
    CFRetain(val);
    return val;
}

CFDictionaryRef siri_sa_downmap_dict(CFDictionaryRef ace_dict,
                                     siri_sa_map_stats_t *stats) {
    if (!ace_dict) return NULL;
    return downmap_dict_internal(ace_dict, stats, 0);
}

CFDataRef siri_sa_downmap_bplist(CFDataRef bplist_data,
                                 siri_sa_map_stats_t *stats) {
    if (!bplist_data) return NULL;
    CFErrorRef err = NULL;
    CFPropertyListRef plist = CFPropertyListCreateWithData(
        kCFAllocatorDefault, bplist_data, kCFPropertyListImmutable, NULL, &err);
    if (err) CFRelease(err);
    if (!plist) return NULL;

    if (CFGetTypeID(plist) != CFDictionaryGetTypeID()) {
        CFRelease(plist);
        return NULL;
    }

    CFDictionaryRef mapped = siri_sa_downmap_dict((CFDictionaryRef)plist, stats);
    CFRelease(plist);
    if (!mapped) return NULL;

    err = NULL;
    CFDataRef out_data = CFPropertyListCreateData(
        kCFAllocatorDefault, mapped, kCFPropertyListBinaryFormat_v1_0, 0, &err);
    if (err) CFRelease(err);
    CFRelease(mapped);
    return out_data;
}

/* =========================================================================
 * Host Unit Test Suite (-DSIRI_SA_MAPPER_TEST)
 * ========================================================================= */
#ifdef SIRI_SA_MAPPER_TEST
#include <assert.h>
#include <stdio.h>

static void assert_all_classes_ios6_allowed(CFTypeRef obj) {
    if (!obj) return;
    CFTypeID tid = CFGetTypeID(obj);
    if (tid == CFDictionaryGetTypeID()) {
        CFDictionaryRef d = (CFDictionaryRef)obj;
        char cls[128] = {0};
        if (cfstr_to_cstr(dict_get_cstr_key(d, "$class"), cls, sizeof(cls))) {
            if (!siri_sa_is_ios6_class(cls)) {
                fprintf(stderr, "FAIL: non-iOS6 class leaked: %s\n", cls);
                abort();
            }
        }
        CFIndex n = CFDictionaryGetCount(d);
        const void **keys = malloc((size_t)n * sizeof(void *));
        const void **vals = malloc((size_t)n * sizeof(void *));
        CFDictionaryGetKeysAndValues(d, keys, vals);
        for (CFIndex i = 0; i < n; i++) {
            assert_all_classes_ios6_allowed((CFTypeRef)vals[i]);
        }
        free(keys);
        free(vals);
    } else if (tid == CFArrayGetTypeID()) {
        CFArrayRef arr = (CFArrayRef)obj;
        for (CFIndex i = 0; i < CFArrayGetCount(arr); i++) {
            assert_all_classes_ios6_allowed(CFArrayGetValueAtIndex(arr, i));
        }
    }
}

static CFMutableDictionaryRef mkdict(void) {
    return CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

static void expect_class(CFDictionaryRef d, const char *expected) {
    char cls[128] = {0};
    assert(cfstr_to_cstr(dict_get_cstr_key(d, "$class"), cls, sizeof(cls)));
    if (strcmp(cls, expected) != 0) {
        fprintf(stderr, "FAIL: expected $class=%s got %s\n", expected, cls);
        abort();
    }
}

int main(void) {
    /* Test 1: Allowlist integrity (381 classes, sorted, key members present) */
    assert(siri_sa_allowlist_count() == 381);
    for (size_t i = 1; i < ALLOWLIST_LEN; i++) {
        assert(strcmp(kIOS6SAObjectsAllowlist[i - 1], kIOS6SAObjectsAllowlist[i]) < 0);
    }
    assert(siri_sa_is_ios6_class("SAUIAddViews"));
    assert(siri_sa_is_ios6_class("SAUIAssistantUtteranceView"));
    assert(siri_sa_is_ios6_class("SAWeatherForecastSnippet"));
    assert(siri_sa_is_ios6_class("SAStockSnippet"));
    assert(siri_sa_is_ios6_class("SASSpeechRecognized"));
    assert(siri_sa_is_ios6_class("SARequestCompleted"));
    assert(siri_sa_is_ios6_class("SAUISnippetList")); /* iOS 6-only */
    assert(!siri_sa_is_ios6_class("SAWeatherTVObject")); /* iOS 10-only */
    assert(!siri_sa_is_ios6_class("SAAnswerDomainObjectSnippet"));
    assert(!siri_sa_is_ios6_class("SAUITemplateTemplatedSnippet"));
    assert(!siri_sa_is_ios6_class(""));
    assert(!siri_sa_is_ios6_class(NULL));

    /* Test 2: SAWeatherTVObject -> SAWeatherObject */
    {
        CFMutableDictionaryRef w = mkdict();
        dict_set_cstr_val(w, "$class", "SAWeatherTVObject");
        dict_set_cstr_val(w, "view", "DAILY");
        siri_sa_map_stats_t st = {0};
        CFDictionaryRef out = siri_sa_downmap_dict(w, &st);
        expect_class(out, "SAWeatherObject");
        assert(st.downmapped_explicit == 1);
        assert_all_classes_ios6_allowed(out);
        CFRelease(out);
        CFRelease(w);
    }

    /* Test 3: SATimerShowAndPerformTimerAction unwrap -> SATimerSet */
    {
        CFMutableDictionaryRef inner = mkdict();
        dict_set_cstr_val(inner, "$class", "SATimerSet");
        CFMutableDictionaryRef wrap = mkdict();
        dict_set_cstr_val(wrap, "$class", "SATimerShowAndPerformTimerAction");
        dict_set_cstr_key(wrap, "timerAction", inner);
        siri_sa_map_stats_t st = {0};
        CFDictionaryRef out = siri_sa_downmap_dict(wrap, &st);
        expect_class(out, "SATimerSet");
        assert(st.unwrapped == 1);
        assert_all_classes_ios6_allowed(out);
        CFRelease(out);
        CFRelease(wrap);
        CFRelease(inner);
    }

    /* Test 4: SASmsSearch recipients[0] -> recipient, senders[0] -> sender */
    {
        CFMutableDictionaryRef sms = mkdict();
        dict_set_cstr_val(sms, "$class", "SASmsSearch");
        CFMutableArrayRef recs = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
        CFStringRef alice = cfstr("Alice");
        CFArrayAppendValue(recs, alice);
        dict_set_cstr_key(sms, "recipients", recs);
        CFDictionaryRef out = siri_sa_downmap_dict(sms, NULL);
        expect_class(out, "SASmsSearch");
        char rbuf[32] = {0};
        assert(cfstr_to_cstr(dict_get_cstr_key(out, "recipient"), rbuf, sizeof(rbuf)));
        assert(strcmp(rbuf, "Alice") == 0);
        CFRelease(out);
        CFRelease(alice);
        CFRelease(recs);
        CFRelease(sms);
    }

    /* Test 5: SAAnswerDomainObjectSnippet -> SAAnswerSnippet + SAAnswerObject + SAAnswerObjectLine */
    {
        CFMutableDictionaryRef da = mkdict();
        dict_set_cstr_val(da, "$class", "SAAnswerDirectAnswer");
        dict_set_cstr_val(da, "answer", "42");
        CFMutableDictionaryRef dom = mkdict();
        dict_set_cstr_val(dom, "$class", "SAAnswerDomainObject");
        dict_set_cstr_val(dom, "title", "The Answer");
        dict_set_cstr_key(dom, "directAnswer", da);
        CFMutableArrayRef answers = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
        CFArrayAppendValue(answers, dom);
        CFMutableDictionaryRef snip = mkdict();
        dict_set_cstr_val(snip, "$class", "SAAnswerDomainObjectSnippet");
        dict_set_cstr_key(snip, "answers", answers);

        CFDictionaryRef out = siri_sa_downmap_dict(snip, NULL);
        expect_class(out, "SAAnswerSnippet");
        assert_all_classes_ios6_allowed(out);
        CFArrayRef out_ans = (CFArrayRef)dict_get_cstr_key(out, "answers");
        assert(out_ans && CFArrayGetCount(out_ans) == 1);
        CFDictionaryRef ao = (CFDictionaryRef)CFArrayGetValueAtIndex(out_ans, 0);
        expect_class(ao, "SAAnswerObject");
        CFArrayRef lines = (CFArrayRef)dict_get_cstr_key(ao, "lines");
        assert(lines && CFArrayGetCount(lines) == 1);
        CFDictionaryRef ln = (CFDictionaryRef)CFArrayGetValueAtIndex(lines, 0);
        expect_class(ln, "SAAnswerObjectLine");
        char ltxt[32] = {0};
        assert(cfstr_to_cstr(dict_get_cstr_key(ln, "text"), ltxt, sizeof(ltxt)));
        assert(strcmp(ltxt, "42") == 0);

        CFRelease(out);
        CFRelease(snip);
        CFRelease(answers);
        CFRelease(dom);
        CFRelease(da);
    }

    /* Test 6: SAMovieV2MovieDetailSnippet -> SAMovieMovieSnippet */
    {
        CFMutableDictionaryRef mv = mkdict();
        dict_set_cstr_val(mv, "$class", "SAMovieV2MovieDetailSnippet");
        dict_set_cstr_val(mv, "name", "Inception");
        CFDictionaryRef out = siri_sa_downmap_dict(mv, NULL);
        expect_class(out, "SAMovieMovieSnippet");
        assert_all_classes_ios6_allowed(out);
        CFDictionaryRef inner = (CFDictionaryRef)dict_get_cstr_key(out, "movie");
        expect_class(inner, "SAMovieMovie");
        CFRelease(out);
        CFRelease(mv);
    }

    /* Test 7: Nested SAUIAddViews with templated + unknown class + bplist roundtrip */
    {
        CFMutableDictionaryRef ti = mkdict();
        dict_set_cstr_val(ti, "$class", "SAUITemplateLabel");
        dict_set_cstr_val(ti, "text", "72 degrees and sunny");
        CFMutableArrayRef items = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
        CFArrayAppendValue(items, ti);
        CFMutableDictionaryRef tmpl = mkdict();
        dict_set_cstr_val(tmpl, "$class", "SAUITemplateTemplatedSnippet");
        dict_set_cstr_key(tmpl, "templateItems", items);

        CFMutableDictionaryRef unk = mkdict();
        dict_set_cstr_val(unk, "$class", "SAFutureUnknownIOS10Snippet");
        dict_set_cstr_val(unk, "title", "Fallback card");

        CFMutableArrayRef views = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
        CFArrayAppendValue(views, tmpl);
        CFArrayAppendValue(views, unk);

        CFMutableDictionaryRef add = mkdict();
        dict_set_cstr_val(add, "$class", "SAUIAddViews");
        dict_set_cstr_key(add, "views", views);

        CFDataRef raw = CFPropertyListCreateData(
            kCFAllocatorDefault, add, kCFPropertyListBinaryFormat_v1_0, 0, NULL);
        assert(raw != NULL);

        siri_sa_map_stats_t st = {0};
        CFDataRef mapped_bp = siri_sa_downmap_bplist(raw, &st);
        assert(mapped_bp != NULL);
        assert(st.passed_through == 1);
        assert(st.downmapped_explicit == 1);
        assert(st.downmapped_fallback == 1);

        CFPropertyListRef decoded = CFPropertyListCreateWithData(
            kCFAllocatorDefault, mapped_bp, kCFPropertyListImmutable, NULL, NULL);
        assert(decoded != NULL && CFGetTypeID(decoded) == CFDictionaryGetTypeID());
        assert_all_classes_ios6_allowed(decoded);
        expect_class((CFDictionaryRef)decoded, "SAUIAddViews");

        CFArrayRef dv = (CFArrayRef)dict_get_cstr_key((CFDictionaryRef)decoded, "views");
        assert(dv && CFArrayGetCount(dv) == 2);
        char tbuf[128] = {0};
        assert(cfstr_to_cstr(dict_get_cstr_key((CFDictionaryRef)CFArrayGetValueAtIndex(dv, 0), "text"),
                             tbuf, sizeof(tbuf)));
        assert(strstr(tbuf, "72 degrees") != NULL);

        CFRelease(decoded);
        CFRelease(mapped_bp);
        CFRelease(raw);
        CFRelease(add);
        CFRelease(views);
        CFRelease(unk);
        CFRelease(tmpl);
        CFRelease(items);
        CFRelease(ti);
    }

    printf("PASS: siri_sa_mapper host unit tests (381-class iOS 6 allowlist + 7 down-map suites)\n");
    return 0;
}
#endif /* SIRI_SA_MAPPER_TEST */
