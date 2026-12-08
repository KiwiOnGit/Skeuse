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

/* siri2_sa_mapper.c — Full iOS 10.2.1 -> iOS 6.1.4 SAObjects (AceObject) down-mapper
 * Project SkeuSE — Round 21 Delegation 2, Area A (siri2) */

#include "siri2_sa_mapper.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Sorted table of all 381 iOS 6.1.4 SAObjects ObjC class names (DSC32 VA 0x36584000) */
static const char *const kIOS6SAObjectsAllowlist[] = {
#include "siri_sa_allowlist.inc"
};

#define ALLOWLIST_LEN (sizeof(kIOS6SAObjectsAllowlist) / sizeof(kIOS6SAObjectsAllowlist[0]))

static int cmp_cstr(const void *key, const void *elem) {
    const char *k = (const char *)key;
    const char *const *e = (const char *const *)elem;
    return strcmp(k, *e);
}

bool siri2_sa_is_ios6_class(const char *class_name) {
    if (!class_name || class_name[0] == '\0') {
        return false;
    }
    return bsearch(class_name,
                   kIOS6SAObjectsAllowlist,
                   ALLOWLIST_LEN,
                   sizeof(kIOS6SAObjectsAllowlist[0]),
                   cmp_cstr) != NULL;
}

size_t siri2_sa_allowlist_count(void) {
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

static void dict_remove_cstr_key(CFMutableDictionaryRef d, const char *key) {
    if (!d || !key) return;
    CFStringRef k = cfstr(key);
    if (!k) return;
    CFDictionaryRemoveValue(d, k);
    CFRelease(k);
}

static void copy_if_present(CFDictionaryRef src, CFMutableDictionaryRef dst, const char *key) {
    CFTypeRef v = dict_get_cstr_key(src, key);
    if (v) {
        dict_set_cstr_key(dst, key, v);
    }
}

static CFMutableDictionaryRef mk_mut_dict(void) {
    return CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

static CFMutableArrayRef mk_mut_array(void) {
    return CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
}

static void append_cfstr_sep(CFMutableStringRef out, CFStringRef s, const char *sep) {
    if (!out || !s || CFStringGetLength(s) == 0) return;
    if (CFStringGetLength(out) > 0 && sep) {
        CFStringAppendCString(out, sep, kCFStringEncodingUTF8);
    }
    CFStringAppend(out, s);
}

static void append_number_as_text(CFMutableStringRef out, CFTypeRef num_or_str, const char *sep) {
    if (!out || !num_or_str) return;
    CFTypeID tid = CFGetTypeID(num_or_str);
    if (tid == CFStringGetTypeID()) {
        append_cfstr_sep(out, (CFStringRef)num_or_str, sep);
    } else if (tid == CFNumberGetTypeID()) {
        double dv = 0.0;
        long long iv = 0;
        char buf[64];
        if (CFNumberIsFloatType((CFNumberRef)num_or_str)) {
            CFNumberGetValue((CFNumberRef)num_or_str, kCFNumberDoubleType, &dv);
            snprintf(buf, sizeof(buf), "%.1f", dv);
        } else {
            CFNumberGetValue((CFNumberRef)num_or_str, kCFNumberLongLongType, &iv);
            snprintf(buf, sizeof(buf), "%lld", iv);
        }
        CFStringRef tmp = cfstr(buf);
        if (tmp) {
            append_cfstr_sep(out, tmp, sep);
            CFRelease(tmp);
        }
    }
}

/* Recursively collect human-readable text snippets from an arbitrary CF object. */
static void collect_readable_text(CFTypeRef obj, CFMutableStringRef out, int depth) {
    if (!obj || !out || depth > 8 || CFStringGetLength(out) > 1024) {
        return;
    }
    CFTypeID tid = CFGetTypeID(obj);
    if (tid == CFStringGetTypeID()) {
        append_cfstr_sep(out, (CFStringRef)obj, " ");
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
            "title", "subtitle", "summaryTitle", "name", "word", "definition",
            "descriptionText", "label", "synopsis", "localizedCategoryName",
            "localizedDescription", "providerName", "query",
            "primaryText", "secondaryText", "headerText", "footerText", "value"
        };
        for (size_t i = 0; i < sizeof(kTextKeys) / sizeof(kTextKeys[0]); i++) {
            CFTypeRef v = dict_get_cstr_key(d, kTextKeys[i]);
            if (v && CFGetTypeID(v) == CFStringGetTypeID()) {
                collect_readable_text(v, out, depth + 1);
            }
        }
        static const char *const kNestedKeys[] = {
            "templateItems", "directAnswer", "structuredAnswers",
            "answers", "items", "lines", "sections", "answerPropertyGroups",
            "answerProperties", "definitionGroups", "definitionEntries",
            "linkedAnswers", "results", "webResults", "newsResults",
            "aceAirQualities", "pollutants", "alternateProviderResults",
            "utteranceView"
        };
        for (size_t i = 0; i < sizeof(kNestedKeys) / sizeof(kNestedKeys[0]); i++) {
            CFTypeRef v = dict_get_cstr_key(d, kNestedKeys[i]);
            if (v) {
                collect_readable_text(v, out, depth + 1);
            }
        }
    }
}

/* Forward declaration for recursive sanitization */
static CFTypeRef downmap_value(CFTypeRef val, siri2_sa_map_stats_t *stats, int depth);
static CFDictionaryRef downmap_dict_internal(CFDictionaryRef src,
                                             siri2_sa_map_stats_t *stats,
                                             int depth);

typedef struct {
    CFMutableDictionaryRef dst;
    siri2_sa_map_stats_t *stats;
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
                                                   siri2_sa_map_stats_t *stats,
                                                   int depth) {
    CFMutableDictionaryRef dst = CFDictionaryCreateMutable(
        kCFAllocatorDefault, CFDictionaryGetCount(src),
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!dst) return NULL;
    copy_ctx_t ctx = { dst, stats, depth };
    CFDictionaryApplyFunction(src, copy_and_downmap_entry, &ctx);
    return dst;
}

static CFMutableDictionaryRef make_utterance_view(CFDictionaryRef src,
                                                  const char *fallback_cls) {
    CFMutableDictionaryRef out = mk_mut_dict();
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
    CFMutableDictionaryRef line = mk_mut_dict();
    if (!line) return NULL;
    dict_set_cstr_val(line, "$class", "SAAnswerObjectLine");
    dict_set_cstr_val(line, "$group", "com.apple.ace.answer");
    if (text) {
        dict_set_cstr_key(line, "text", text);
    }
    return line;
}

static void append_answer_line(CFMutableArrayRef lines, CFStringRef text) {
    if (!lines || !text || CFStringGetLength(text) == 0) return;
    CFMutableDictionaryRef ln = make_answer_line(text);
    if (ln) {
        CFArrayAppendValue(lines, ln);
        CFRelease(ln);
    }
}

static CFMutableDictionaryRef make_answer_object(CFStringRef title, CFArrayRef lines) {
    CFMutableDictionaryRef obj = mk_mut_dict();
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

static CFMutableDictionaryRef make_punchout(CFDictionaryRef src,
                                            CFStringRef uri,
                                            CFStringRef app_name,
                                            CFStringRef bundle_id) {
    CFMutableDictionaryRef out = mk_mut_dict();
    if (!out) return NULL;
    dict_set_cstr_val(out, "$class", "SAUIAppPunchOut");
    dict_set_cstr_val(out, "$group", "com.apple.ace.assistant");
    if (src) {
        copy_if_present(src, out, "aceId");
        copy_if_present(src, out, "refId");
        copy_if_present(src, out, "punchOutName");
    }
    if (uri) dict_set_cstr_key(out, "punchOutUri", uri);
    if (app_name) dict_set_cstr_key(out, "appDisplayName", app_name);
    if (bundle_id) dict_set_cstr_key(out, "bundleId", bundle_id);
    return out;
}

/* --- Domain Down-Mappers --- */

/* Answers: extract lines from SAAnswerSummaryStructuredAnswer / Dictionary / Social / Direct */
static CFMutableDictionaryRef downmap_answer_domain_object(CFDictionaryRef src) {
    CFMutableArrayRef lines = mk_mut_array();
    if (!lines) return NULL;
    CFStringRef title = NULL;

    /* 1. Direct answer (SAAnswerDirectAnswer: answer, speakableAnswer) */
    CFTypeRef da = dict_get_cstr_key(src, "directAnswer");
    if (da && CFGetTypeID(da) == CFDictionaryGetTypeID()) {
        CFTypeRef ans = dict_get_cstr_key((CFDictionaryRef)da, "answer");
        if (!ans) ans = dict_get_cstr_key((CFDictionaryRef)da, "speakableAnswer");
        if (ans && CFGetTypeID(ans) == CFStringGetTypeID()) {
            append_answer_line(lines, (CFStringRef)ans);
        }
    } else {
        /* Standalone SAAnswerDirectAnswer passed directly */
        CFTypeRef ans = dict_get_cstr_key(src, "answer");
        if (!ans) ans = dict_get_cstr_key(src, "speakableAnswer");
        if (ans && CFGetTypeID(ans) == CFStringGetTypeID()) {
            append_answer_line(lines, (CFStringRef)ans);
        }
    }

    /* 2. Structured answers (Summary, Dictionary, Social) */
    CFTypeRef sa = dict_get_cstr_key(src, "structuredAnswers");
    if (sa && CFGetTypeID(sa) == CFArrayGetTypeID()) {
        CFArrayRef arr = (CFArrayRef)sa;
        CFIndex n = CFArrayGetCount(arr);
        for (CFIndex i = 0; i < n; i++) {
            CFTypeRef elem = CFArrayGetValueAtIndex(arr, i);
            if (!elem || CFGetTypeID(elem) != CFDictionaryGetTypeID()) continue;
            CFDictionaryRef sd = (CFDictionaryRef)elem;

            CFTypeRef st = dict_get_cstr_key(sd, "title");
            if (!st) st = dict_get_cstr_key(sd, "word");
            if (!title && st && CFGetTypeID(st) == CFStringGetTypeID()) {
                title = (CFStringRef)st;
            }

            /* SAAnswerSummaryStructuredAnswer.text */
            CFTypeRef stxt = dict_get_cstr_key(sd, "text");
            if (stxt && CFGetTypeID(stxt) == CFStringGetTypeID()) {
                append_answer_line(lines, (CFStringRef)stxt);
            }

            /* SAAnswerSummaryStructuredAnswer.answerPropertyGroups -> answerProperties */
            CFTypeRef pgs = dict_get_cstr_key(sd, "answerPropertyGroups");
            if (pgs && CFGetTypeID(pgs) == CFArrayGetTypeID()) {
                CFArrayRef pg_arr = (CFArrayRef)pgs;
                for (CFIndex j = 0; j < CFArrayGetCount(pg_arr); j++) {
                    CFTypeRef pg = CFArrayGetValueAtIndex(pg_arr, j);
                    if (!pg || CFGetTypeID(pg) != CFDictionaryGetTypeID()) continue;
                    CFTypeRef props = dict_get_cstr_key((CFDictionaryRef)pg, "answerProperties");
                    if (!props || CFGetTypeID(props) != CFArrayGetTypeID()) continue;
                    CFArrayRef p_arr = (CFArrayRef)props;
                    for (CFIndex k = 0; k < CFArrayGetCount(p_arr); k++) {
                        CFTypeRef pr = CFArrayGetValueAtIndex(p_arr, k);
                        if (!pr || CFGetTypeID(pr) != CFDictionaryGetTypeID()) continue;
                        CFTypeRef pname = dict_get_cstr_key((CFDictionaryRef)pr, "name");
                        CFTypeRef pval  = dict_get_cstr_key((CFDictionaryRef)pr, "value");
                        CFMutableStringRef row = CFStringCreateMutable(kCFAllocatorDefault, 0);
                        if (row) {
                            if (pname && CFGetTypeID(pname) == CFStringGetTypeID()) {
                                CFStringAppend(row, (CFStringRef)pname);
                                if (pval && CFGetTypeID(pval) == CFStringGetTypeID()) {
                                    CFStringAppendCString(row, ": ", kCFStringEncodingUTF8);
                                }
                            }
                            if (pval && CFGetTypeID(pval) == CFStringGetTypeID()) {
                                CFStringAppend(row, (CFStringRef)pval);
                            }
                            append_answer_line(lines, row);
                            CFRelease(row);
                        }
                    }
                }
            }

            /* SAAnswerDictionaryStructuredAnswer.definitionGroups -> definitionEntries */
            CFTypeRef dgs = dict_get_cstr_key(sd, "definitionGroups");
            if (dgs && CFGetTypeID(dgs) == CFArrayGetTypeID()) {
                CFArrayRef dg_arr = (CFArrayRef)dgs;
                for (CFIndex j = 0; j < CFArrayGetCount(dg_arr); j++) {
                    CFTypeRef dg = CFArrayGetValueAtIndex(dg_arr, j);
                    if (!dg || CFGetTypeID(dg) != CFDictionaryGetTypeID()) continue;
                    CFTypeRef pos = dict_get_cstr_key((CFDictionaryRef)dg, "partOfSpeech");
                    CFTypeRef entries = dict_get_cstr_key((CFDictionaryRef)dg, "definitionEntries");
                    if (!entries || CFGetTypeID(entries) != CFArrayGetTypeID()) continue;
                    CFArrayRef e_arr = (CFArrayRef)entries;
                    for (CFIndex k = 0; k < CFArrayGetCount(e_arr); k++) {
                        CFTypeRef ent = CFArrayGetValueAtIndex(e_arr, k);
                        if (!ent || CFGetTypeID(ent) != CFDictionaryGetTypeID()) continue;
                        CFTypeRef def = dict_get_cstr_key((CFDictionaryRef)ent, "definition");
                        if (def && CFGetTypeID(def) == CFStringGetTypeID()) {
                            CFMutableStringRef row = CFStringCreateMutable(kCFAllocatorDefault, 0);
                            if (row) {
                                if (pos && CFGetTypeID(pos) == CFStringGetTypeID()) {
                                    CFStringAppendCString(row, "(", kCFStringEncodingUTF8);
                                    CFStringAppend(row, (CFStringRef)pos);
                                    CFStringAppendCString(row, ") ", kCFStringEncodingUTF8);
                                }
                                CFStringAppend(row, (CFStringRef)def);
                                append_answer_line(lines, row);
                                CFRelease(row);
                            }
                        }
                    }
                }
            }

            /* SAAnswerLinkedAnswerGroup.linkedAnswers */
            CFTypeRef las = dict_get_cstr_key(sd, "linkedAnswers");
            if (las && CFGetTypeID(las) == CFArrayGetTypeID()) {
                CFArrayRef la_arr = (CFArrayRef)las;
                for (CFIndex j = 0; j < CFArrayGetCount(la_arr); j++) {
                    CFTypeRef la = CFArrayGetValueAtIndex(la_arr, j);
                    if (!la || CFGetTypeID(la) != CFDictionaryGetTypeID()) continue;
                    CFTypeRef lname = dict_get_cstr_key((CFDictionaryRef)la, "name");
                    CFTypeRef ldesc = dict_get_cstr_key((CFDictionaryRef)la, "descriptionText");
                    CFMutableStringRef row = CFStringCreateMutable(kCFAllocatorDefault, 0);
                    if (row) {
                        if (lname && CFGetTypeID(lname) == CFStringGetTypeID()) {
                            append_cfstr_sep(row, (CFStringRef)lname, NULL);
                        }
                        if (ldesc && CFGetTypeID(ldesc) == CFStringGetTypeID()) {
                            append_cfstr_sep(row, (CFStringRef)ldesc, " - ");
                        }
                        append_answer_line(lines, row);
                        CFRelease(row);
                    }
                }
            }
        }
    }

    if (!title) {
        CFTypeRef t = dict_get_cstr_key(src, "title");
        if (!t) t = dict_get_cstr_key(src, "word");
        if (t && CFGetTypeID(t) == CFStringGetTypeID()) {
            title = (CFStringRef)t;
        }
    }

    if (CFArrayGetCount(lines) == 0) {
        CFMutableStringRef fallback = CFStringCreateMutable(kCFAllocatorDefault, 0);
        if (fallback) {
            collect_readable_text(src, fallback, 0);
            append_answer_line(lines, fallback);
            CFRelease(fallback);
        }
    }

    CFMutableDictionaryRef obj = make_answer_object(title, lines);
    CFRelease(lines);
    return obj;
}

/* Weather: SAWeatherAirQualitySnippet -> SAAnswerSnippet (AQI + pollutants) */
static CFMutableDictionaryRef downmap_weather_air_quality(CFDictionaryRef src,
                                                          siri2_sa_map_stats_t *stats,
                                                          int depth) {
    CFMutableDictionaryRef out = mk_mut_dict();
    if (!out) return NULL;
    dict_set_cstr_val(out, "$class", "SAAnswerSnippet");
    dict_set_cstr_val(out, "$group", "com.apple.ace.answer");
    copy_if_present(src, out, "aceId");
    copy_if_present(src, out, "refId");
    copy_if_present(src, out, "viewId");

    CFTypeRef punch = dict_get_cstr_key(src, "appPunchOut");
    if (punch && CFGetTypeID(punch) == CFDictionaryGetTypeID()) {
        CFDictionaryRef mp = downmap_dict_internal((CFDictionaryRef)punch, stats, depth + 1);
        if (mp) {
            dict_set_cstr_key(out, "answerPunchOut", mp);
            CFRelease(mp);
        }
    }

    CFMutableArrayRef answers = mk_mut_array();
    CFTypeRef aqs = dict_get_cstr_key(src, "aceAirQualities");
    if (aqs && CFGetTypeID(aqs) == CFArrayGetTypeID()) {
        CFArrayRef arr = (CFArrayRef)aqs;
        for (CFIndex i = 0; i < CFArrayGetCount(arr); i++) {
            CFTypeRef elem = CFArrayGetValueAtIndex(arr, i);
            if (!elem || CFGetTypeID(elem) != CFDictionaryGetTypeID()) continue;
            CFDictionaryRef aq = (CFDictionaryRef)elem;
            CFMutableArrayRef lines = mk_mut_array();
            CFMutableStringRef summary = CFStringCreateMutable(kCFAllocatorDefault, 0);
            if (summary) {
                CFTypeRef idx = dict_get_cstr_key(aq, "airQualityIndex");
                CFTypeRef cat = dict_get_cstr_key(aq, "localizedCategoryName");
                if (idx) {
                    CFStringAppendCString(summary, "AQI ", kCFStringEncodingUTF8);
                    append_number_as_text(summary, idx, NULL);
                }
                if (cat && CFGetTypeID(cat) == CFStringGetTypeID()) {
                    append_cfstr_sep(summary, (CFStringRef)cat, " - ");
                }
                append_answer_line(lines, summary);
                CFRelease(summary);
            }
            CFTypeRef polls = dict_get_cstr_key(aq, "pollutants");
            if (polls && CFGetTypeID(polls) == CFArrayGetTypeID()) {
                CFArrayRef parr = (CFArrayRef)polls;
                for (CFIndex j = 0; j < CFArrayGetCount(parr); j++) {
                    CFTypeRef pe = CFArrayGetValueAtIndex(parr, j);
                    if (!pe || CFGetTypeID(pe) != CFDictionaryGetTypeID()) continue;
                    CFDictionaryRef pd = (CFDictionaryRef)pe;
                    CFMutableStringRef row = CFStringCreateMutable(kCFAllocatorDefault, 0);
                    if (row) {
                        CFTypeRef pn = dict_get_cstr_key(pd, "name");
                        CFTypeRef pa = dict_get_cstr_key(pd, "amount");
                        if (pn && CFGetTypeID(pn) == CFStringGetTypeID()) {
                            append_cfstr_sep(row, (CFStringRef)pn, NULL);
                        }
                        if (pa) {
                            append_number_as_text(row, pa, ": ");
                        }
                        append_answer_line(lines, row);
                        CFRelease(row);
                    }
                }
            }
            CFTypeRef t = dict_get_cstr_key(src, "title");
            CFStringRef title = (t && CFGetTypeID(t) == CFStringGetTypeID())
                ? (CFStringRef)t : NULL;
            CFMutableDictionaryRef ao = make_answer_object(title, lines);
            if (ao) {
                CFArrayAppendValue(answers, ao);
                CFRelease(ao);
            }
            CFRelease(lines);
        }
    }

    if (CFArrayGetCount(answers) == 0) {
        CFRelease(answers);
        CFRelease(out);
        return make_utterance_view(src, "Weather Air Quality");
    }

    dict_set_cstr_key(out, "answers", answers);
    CFRelease(answers);
    return out;
}

/* Web: SAWebSnippet / SAWebObject / SAWebWebSearchResult -> SAAnswerSnippet + SAUIAppPunchOut */
static void collect_web_results(CFArrayRef res_arr,
                                CFMutableArrayRef out_answers,
                                CFStringRef *first_url_out) {
    if (!res_arr || !out_answers) return;
    CFIndex n = CFArrayGetCount(res_arr);
    for (CFIndex i = 0; i < n && CFArrayGetCount(out_answers) < 8; i++) {
        CFTypeRef elem = CFArrayGetValueAtIndex(res_arr, i);
        if (!elem || CFGetTypeID(elem) != CFDictionaryGetTypeID()) continue;
        CFDictionaryRef rd = (CFDictionaryRef)elem;
        CFTypeRef title = dict_get_cstr_key(rd, "title");
        CFTypeRef desc  = dict_get_cstr_key(rd, "descriptionText");
        CFTypeRef url   = dict_get_cstr_key(rd, "url");
        CFTypeRef src_s = dict_get_cstr_key(rd, "source");

        if (first_url_out && !*first_url_out && url &&
            CFGetTypeID(url) == CFStringGetTypeID() &&
            CFStringGetLength((CFStringRef)url) > 0) {
            *first_url_out = (CFStringRef)url;
        }

        CFMutableArrayRef lines = mk_mut_array();
        if (desc && CFGetTypeID(desc) == CFStringGetTypeID()) {
            append_answer_line(lines, (CFStringRef)desc);
        }
        if (src_s && CFGetTypeID(src_s) == CFStringGetTypeID()) {
            append_answer_line(lines, (CFStringRef)src_s);
        }
        if (url && CFGetTypeID(url) == CFStringGetTypeID()) {
            append_answer_line(lines, (CFStringRef)url);
        }
        CFStringRef tstr = (title && CFGetTypeID(title) == CFStringGetTypeID())
            ? (CFStringRef)title : NULL;
        if (tstr || CFArrayGetCount(lines) > 0) {
            CFMutableDictionaryRef ao = make_answer_object(tstr, lines);
            if (ao) {
                CFArrayAppendValue(out_answers, ao);
                CFRelease(ao);
            }
        }
        CFRelease(lines);
    }
}

static CFMutableDictionaryRef downmap_web_snippet(CFDictionaryRef src) {
    CFDictionaryRef search_res = src;
    CFTypeRef ws = dict_get_cstr_key(src, "webSearch");
    if (ws && CFGetTypeID(ws) == CFDictionaryGetTypeID()) {
        search_res = (CFDictionaryRef)ws;
    }
    CFTypeRef res = dict_get_cstr_key(search_res, "results");
    if (res && CFGetTypeID(res) == CFDictionaryGetTypeID()) {
        search_res = (CFDictionaryRef)res;
    }

    CFMutableArrayRef answers = mk_mut_array();
    CFStringRef first_url = NULL;

    static const char *const kResultArrayKeys[] = {
        "webResults", "newsResults", "videoResults", "imageResults", "relatedSearchResults"
    };
    for (size_t i = 0; i < sizeof(kResultArrayKeys) / sizeof(kResultArrayKeys[0]); i++) {
        CFTypeRef arr = dict_get_cstr_key(search_res, kResultArrayKeys[i]);
        if (arr && CFGetTypeID(arr) == CFArrayGetTypeID()) {
            collect_web_results((CFArrayRef)arr, answers, &first_url);
        }
    }

    if (CFArrayGetCount(answers) == 0) {
        CFRelease(answers);
        return make_utterance_view(src, "Web Results");
    }

    CFMutableDictionaryRef out = mk_mut_dict();
    if (!out) {
        CFRelease(answers);
        return NULL;
    }
    dict_set_cstr_val(out, "$class", "SAAnswerSnippet");
    dict_set_cstr_val(out, "$group", "com.apple.ace.answer");
    copy_if_present(src, out, "aceId");
    copy_if_present(src, out, "refId");
    copy_if_present(src, out, "viewId");
    dict_set_cstr_key(out, "answers", answers);
    CFRelease(answers);

    if (first_url) {
        CFStringRef safari_name = cfstr("Safari");
        CFStringRef safari_bid  = cfstr("com.apple.mobilesafari");
        CFMutableDictionaryRef po = make_punchout(NULL, first_url, safari_name, safari_bid);
        if (po) {
            dict_set_cstr_key(out, "answerPunchOut", po);
            CFRelease(po);
        }
        if (safari_name) CFRelease(safari_name);
        if (safari_bid) CFRelease(safari_bid);
    }
    return out;
}

/* Phone: SAPhoneVoiceMailSnippet / SAPhoneCallHistory -> SAAnswerSnippet */
static CFMutableDictionaryRef downmap_phone_voicemail_or_history(CFDictionaryRef src) {
    CFMutableArrayRef answers = mk_mut_array();
    CFTypeRef calls = dict_get_cstr_key(src, "calls");
    if (calls && CFGetTypeID(calls) == CFArrayGetTypeID()) {
        CFArrayRef arr = (CFArrayRef)calls;
        for (CFIndex i = 0; i < CFArrayGetCount(arr); i++) {
            CFTypeRef elem = CFArrayGetValueAtIndex(arr, i);
            if (!elem || CFGetTypeID(elem) != CFDictionaryGetTypeID()) continue;
            CFDictionaryRef c = (CFDictionaryRef)elem;
            CFMutableArrayRef lines = mk_mut_array();
            CFStringRef title = NULL;
            CFTypeRef contact = dict_get_cstr_key(c, "contact");
            if (contact && CFGetTypeID(contact) == CFDictionaryGetTypeID()) {
                CFTypeRef cname = dict_get_cstr_key((CFDictionaryRef)contact, "displayText");
                if (!cname) cname = dict_get_cstr_key((CFDictionaryRef)contact, "data");
                if (cname && CFGetTypeID(cname) == CFStringGetTypeID()) {
                    title = (CFStringRef)cname;
                }
            }
            CFTypeRef len = dict_get_cstr_key(c, "length");
            if (len) {
                CFMutableStringRef dur = CFStringCreateMutable(kCFAllocatorDefault, 0);
                if (dur) {
                    CFStringAppendCString(dur, "Duration: ", kCFStringEncodingUTF8);
                    append_number_as_text(dur, len, NULL);
                    CFStringAppendCString(dur, "s", kCFStringEncodingUTF8);
                    append_answer_line(lines, dur);
                    CFRelease(dur);
                }
            }
            if (!title) {
                CFStringRef def_t = cfstr("Voicemail");
                CFMutableDictionaryRef ao = make_answer_object(def_t, lines);
                if (ao) { CFArrayAppendValue(answers, ao); CFRelease(ao); }
                if (def_t) CFRelease(def_t);
            } else {
                CFMutableDictionaryRef ao = make_answer_object(title, lines);
                if (ao) { CFArrayAppendValue(answers, ao); CFRelease(ao); }
            }
            CFRelease(lines);
        }
    }
    if (CFArrayGetCount(answers) == 0) {
        CFRelease(answers);
        return make_utterance_view(src, "Phone");
    }
    CFMutableDictionaryRef out = mk_mut_dict();
    if (!out) {
        CFRelease(answers);
        return NULL;
    }
    dict_set_cstr_val(out, "$class", "SAAnswerSnippet");
    dict_set_cstr_val(out, "$group", "com.apple.ace.answer");
    copy_if_present(src, out, "aceId");
    copy_if_present(src, out, "refId");
    copy_if_present(src, out, "viewId");
    dict_set_cstr_key(out, "answers", answers);
    CFRelease(answers);
    return out;
}

/* --- Main Recursive Down-Mapper --- */

static CFDictionaryRef downmap_dict_internal(CFDictionaryRef src,
                                             siri2_sa_map_stats_t *stats,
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
        return clone_dict_recursive(src, stats, depth);
    }

    if (stats) stats->objects_seen++;

    /* =====================================================================
     * 1. Fast path: class is in the 381-class iOS 6.1.4 SAObjects allowlist.
     *    Still apply property compatibility fixups for shared classes!
     * ===================================================================== */
    if (siri2_sa_is_ios6_class(cls)) {
        if (stats) stats->passed_through++;
        CFMutableDictionaryRef out = clone_dict_recursive(src, stats, depth);
        if (!out) return NULL;

        /* SMS: SASmsSearch recipients[0] -> recipient, senders[0] -> sender */
        if (strcmp(cls, "SASmsSearch") == 0) {
            if (!dict_get_cstr_key(out, "recipient")) {
                CFTypeRef recs = dict_get_cstr_key(out, "recipients");
                if (recs && CFGetTypeID(recs) == CFArrayGetTypeID() &&
                    CFArrayGetCount((CFArrayRef)recs) > 0) {
                    dict_set_cstr_key(out, "recipient",
                                      CFArrayGetValueAtIndex((CFArrayRef)recs, 0));
                    if (stats) stats->fixups_applied++;
                }
            }
            if (!dict_get_cstr_key(out, "sender")) {
                CFTypeRef snds = dict_get_cstr_key(out, "senders");
                if (snds && CFGetTypeID(snds) == CFArrayGetTypeID() &&
                    CFArrayGetCount((CFArrayRef)snds) > 0) {
                    dict_set_cstr_key(out, "sender",
                                      CFArrayGetValueAtIndex((CFArrayRef)snds, 0));
                    if (stats) stats->fixups_applied++;
                }
            }
        }
        /* Alarm: SAAlarmUpdate modifications[0] -> top-level hour/minute/label/enabled */
        else if (strcmp(cls, "SAAlarmUpdate") == 0) {
            CFTypeRef mods = dict_get_cstr_key(src, "modifications");
            if (mods && CFGetTypeID(mods) == CFArrayGetTypeID() &&
                CFArrayGetCount((CFArrayRef)mods) > 0) {
                CFTypeRef m0 = CFArrayGetValueAtIndex((CFArrayRef)mods, 0);
                if (m0 && CFGetTypeID(m0) == CFDictionaryGetTypeID()) {
                    CFDictionaryRef md = (CFDictionaryRef)m0;
                    if (!dict_get_cstr_key(out, "alarmId")) copy_if_present(md, out, "alarmId");
                    if (!dict_get_cstr_key(out, "hour"))    copy_if_present(md, out, "hour");
                    if (!dict_get_cstr_key(out, "minute"))  copy_if_present(md, out, "minute");
                    if (!dict_get_cstr_key(out, "label"))   copy_if_present(md, out, "label");
                    if (!dict_get_cstr_key(out, "enabled")) copy_if_present(md, out, "enabled");
                    if (!dict_get_cstr_key(out, "addedFrequency")) copy_if_present(md, out, "addedFrequency");
                    if (!dict_get_cstr_key(out, "removedFrequency")) copy_if_present(md, out, "removedFrequency");
                    dict_remove_cstr_key(out, "modifications");
                    if (stats) stats->fixups_applied++;
                }
            }
        }
        /* Phone: SAPhoneSearch contacts[0] -> incomingPhoneNumber/outgoingPhoneNumber */
        else if (strcmp(cls, "SAPhoneSearch") == 0) {
            CFTypeRef contacts = dict_get_cstr_key(out, "contacts");
            if (contacts && CFGetTypeID(contacts) == CFArrayGetTypeID() &&
                CFArrayGetCount((CFArrayRef)contacts) > 0) {
                CFTypeRef c0 = CFArrayGetValueAtIndex((CFArrayRef)contacts, 0);
                if (!dict_get_cstr_key(out, "incomingPhoneNumber") &&
                    !dict_get_cstr_key(out, "outgoingPhoneNumber")) {
                    dict_set_cstr_key(out, "incomingPhoneNumber", c0);
                    if (stats) stats->fixups_applied++;
                }
            }
        }
        /* Weather: SAWeatherCurrentConditions — copy temperature to feelsLike if absent */
        else if (strcmp(cls, "SAWeatherCurrentConditions") == 0) {
            if (!dict_get_cstr_key(out, "feelsLike")) {
                CFTypeRef temp = dict_get_cstr_key(out, "temperature");
                if (temp) {
                    dict_set_cstr_key(out, "feelsLike", temp);
                    if (stats) stats->fixups_applied++;
                }
            }
        }
        /* PunchOut: SAUIAppPunchOut — strip iOS 10-only keys that could confuse iOS 6 */
        else if (strcmp(cls, "SAUIAppPunchOut") == 0) {
            dict_remove_cstr_key(out, "launchOptions");
            dict_remove_cstr_key(out, "launchOverSiri");
            dict_remove_cstr_key(out, "predefinedButtonType");
        }
        return out;
    }

    /* =====================================================================
     * 2. Explicit iOS 10-only class down-mappers (all 8+ domains)
     * ===================================================================== */

    /* --- WEATHER --- */
    if (strcmp(cls, "SAWeatherTVObject") == 0 ||
        strcmp(cls, "SAWeatherAbstractObject") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef out = clone_dict_recursive(src, stats, depth);
        if (!out) return NULL;
        dict_set_cstr_val(out, "$class", "SAWeatherObject");
        dict_set_cstr_val(out, "$group", "com.apple.ace.weather");
        return out;
    }
    if (strcmp(cls, "SAWeatherAirQualitySnippet") == 0) {
        if (stats) stats->downmapped_explicit++;
        return downmap_weather_air_quality(src, stats, depth);
    }

    /* --- TIMER --- */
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
    if (strcmp(cls, "SATimerTimerShow") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef out = clone_dict_recursive(src, stats, depth);
        if (!out) return NULL;
        dict_set_cstr_val(out, "$class", "SATimerSnippet");
        dict_set_cstr_val(out, "$group", "com.apple.ace.timer");
        return out;
    }

    /* --- ALARM --- */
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
    if (strcmp(cls, "SAAlarmAlarmShow") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef out = clone_dict_recursive(src, stats, depth);
        if (!out) return NULL;
        dict_set_cstr_val(out, "$class", "SAAlarmSnippet");
        dict_set_cstr_val(out, "$group", "com.apple.ace.alarm");
        return out;
    }
    if (strcmp(cls, "SAAlarmAceAlarmWrap") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef out = clone_dict_recursive(src, stats, depth);
        if (!out) return NULL;
        dict_set_cstr_val(out, "$class", "SAAlarmObject");
        dict_set_cstr_val(out, "$group", "com.apple.ace.alarm");
        return out;
    }

    /* --- SMS --- */
    if (strcmp(cls, "SASmsDraftShow") == 0 ||
        strcmp(cls, "SAUIShowSmsMessage") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFTypeRef sms = dict_get_cstr_key(src, "sms");
        if (sms && CFGetTypeID(sms) == CFDictionaryGetTypeID()) {
            CFMutableDictionaryRef out = mk_mut_dict();
            if (!out) return NULL;
            dict_set_cstr_val(out, "$class", "SASmsSnippet");
            dict_set_cstr_val(out, "$group", "com.apple.ace.sms");
            copy_if_present(src, out, "aceId");
            copy_if_present(src, out, "refId");
            copy_if_present(src, out, "viewId");
            CFDictionaryRef msms = downmap_dict_internal((CFDictionaryRef)sms, stats, depth + 1);
            if (msms) {
                CFMutableArrayRef arr = mk_mut_array();
                CFArrayAppendValue(arr, msms);
                dict_set_cstr_key(out, "smss", arr);
                CFRelease(arr);
                CFRelease(msms);
            }
            return out;
        }
        return make_utterance_view(src, "Messages");
    }
    if (strcmp(cls, "SASmsGroupSearch") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef out = clone_dict_recursive(src, stats, depth);
        if (!out) return NULL;
        dict_set_cstr_val(out, "$class", "SASmsSearch");
        dict_set_cstr_val(out, "$group", "com.apple.ace.sms");
        return out;
    }
    if (strcmp(cls, "SASmsGroupSearchCompleted") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef out = clone_dict_recursive(src, stats, depth);
        if (!out) return NULL;
        dict_set_cstr_val(out, "$class", "SASmsSearchCompleted");
        dict_set_cstr_val(out, "$group", "com.apple.ace.sms");
        return out;
    }

    /* --- PHONE --- */
    if (strcmp(cls, "SAPhoneCallEmergencySnippet") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef out = clone_dict_recursive(src, stats, depth);
        if (!out) return NULL;
        dict_set_cstr_val(out, "$class", "SAPhoneCallSnippet");
        dict_set_cstr_val(out, "$group", "com.apple.ace.phone");
        return out;
    }
    if (strcmp(cls, "SAPhoneVoiceMailSnippet") == 0 ||
        strcmp(cls, "SAPhoneVoiceMailItemList") == 0 ||
        strcmp(cls, "SAPhoneCallHistory") == 0) {
        if (stats) stats->downmapped_explicit++;
        return downmap_phone_voicemail_or_history(src);
    }

    /* --- PUNCHOUT & CORE UI --- */
    if (strcmp(cls, "SAUILaunchAppWithParameters") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFTypeRef bid = dict_get_cstr_key(src, "appBundleId");
        CFStringRef bid_s = (bid && CFGetTypeID(bid) == CFStringGetTypeID())
            ? (CFStringRef)bid : NULL;
        return make_punchout(src, NULL, bid_s, bid_s);
    }
    if (strcmp(cls, "SAUIDialogPunchout") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFTypeRef uv = dict_get_cstr_key(src, "utteranceView");
        if (uv && CFGetTypeID(uv) == CFDictionaryGetTypeID()) {
            return downmap_dict_internal((CFDictionaryRef)uv, stats, depth + 1);
        }
        CFTypeRef bv = dict_get_cstr_key(src, "buttonView");
        if (bv && CFGetTypeID(bv) == CFDictionaryGetTypeID()) {
            return downmap_dict_internal((CFDictionaryRef)bv, stats, depth + 1);
        }
        return make_utterance_view(src, "Open App");
    }
    if (strcmp(cls, "SAUIDelayedConfirmationView") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef out = clone_dict_recursive(src, stats, depth);
        if (!out) return NULL;
        dict_set_cstr_val(out, "$class", "SAUIConfirmationView");
        dict_set_cstr_val(out, "$group", "com.apple.ace.assistant");
        dict_remove_cstr_key(out, "autoConfirmDelay");
        return out;
    }
    if (strcmp(cls, "SAUIAlternateProviderSnippet") == 0) {
        if (stats) stats->downmapped_explicit++;
        return make_utterance_view(src, "Alternate Provider");
    }

    /* --- WEB & ANSWERS --- */
    if (strcmp(cls, "SAAnswerDomainObjectSnippet") == 0 ||
        strcmp(cls, "SAAnswerSearchResults") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef out = mk_mut_dict();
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

        CFMutableArrayRef mapped_answers = mk_mut_array();
        CFTypeRef answers = dict_get_cstr_key(src, "answers");
        if (!answers) answers = dict_get_cstr_key(src, "results");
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

    if (strcmp(cls, "SAAnswerDomainObject") == 0 ||
        strcmp(cls, "SAAnswerDirectAnswer") == 0 ||
        strcmp(cls, "SAAnswerSummaryStructuredAnswer") == 0 ||
        strcmp(cls, "SAAnswerDictionaryStructuredAnswer") == 0 ||
        strcmp(cls, "SAAnswerLinkedAnswerGroup") == 0) {
        if (stats) stats->downmapped_explicit++;
        return downmap_answer_domain_object(src);
    }

    if (strcmp(cls, "SAWebSnippet") == 0 ||
        strcmp(cls, "SAWebObject") == 0 ||
        strcmp(cls, "SAWebWebSearchResult") == 0) {
        if (stats) stats->downmapped_explicit++;
        return downmap_web_snippet(src);
    }

    /* --- LOCAL SEARCH --- */
    if (strcmp(cls, "SALocalSearchShowPlaceDetails") == 0 ||
        strcmp(cls, "SALocalSearchMapItemList") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFTypeRef items = dict_get_cstr_key(src, "items");
        if (!items) items = dict_get_cstr_key(src, "mapItems");
        if (items && CFGetTypeID(items) == CFArrayGetTypeID()) {
            CFMutableDictionaryRef out = mk_mut_dict();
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

    /* --- MOVIES --- */
    if (strcmp(cls, "SAMovieV2MovieDetailSnippet") == 0) {
        if (stats) stats->downmapped_explicit++;
        CFMutableDictionaryRef movie = mk_mut_dict();
        CFMutableDictionaryRef out = mk_mut_dict();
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
    if (strcmp(cls, "SAMovieV2MovieListSnippet") == 0) {
        if (stats) stats->downmapped_explicit++;
        return make_utterance_view(src, "Movies");
    }

    /* --- CORE UI (10-only templated/hint/tip/JSON views) --- */
    if (strcmp(cls, "SAUITemplateTemplatedSnippet") == 0 ||
        strcmp(cls, "SAUITemplateTemplatedModalView") == 0 ||
        strcmp(cls, "SAUIAttributionSnippet") == 0 ||
        strcmp(cls, "SAUIAssistantHintView") == 0 ||
        strcmp(cls, "SAUIAssistantTipView") == 0 ||
        strcmp(cls, "SAUISiriSearchJSONSnippet") == 0 ||
        strcmp(cls, "SAUISiriSearchJSONView") == 0) {
        if (stats) stats->downmapped_explicit++;
        return make_utterance_view(src, cls);
    }

    /* =====================================================================
     * 3. Safe generic fallback for ANY other iOS 7-10 class
     * ===================================================================== */
    if (stats) stats->downmapped_fallback++;
    return make_utterance_view(src, cls);
}

static CFTypeRef downmap_value(CFTypeRef val, siri2_sa_map_stats_t *stats, int depth) {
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

CFDictionaryRef siri2_sa_downmap_dict(CFDictionaryRef ace_dict,
                                      siri2_sa_map_stats_t *stats) {
    if (!ace_dict) return NULL;
    return downmap_dict_internal(ace_dict, stats, 0);
}

CFDataRef siri2_sa_downmap_bplist(CFDataRef bplist_data,
                                  siri2_sa_map_stats_t *stats) {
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

    CFDictionaryRef mapped = siri2_sa_downmap_dict((CFDictionaryRef)plist, stats);
    CFRelease(plist);
    if (!mapped) return NULL;

    err = NULL;
    CFDataRef out_data = CFPropertyListCreateData(
        kCFAllocatorDefault, mapped, kCFPropertyListBinaryFormat_v1_0, 0, &err);
    if (err) CFRelease(err);
    CFRelease(mapped);
    return out_data;
}

/* Host Unit Test Suite (-DSIRI2_SA_MAPPER_TEST, ASan + UBSan verified)
 * Covers all 8 required domains: */
#ifdef SIRI2_SA_MAPPER_TEST
#include <assert.h>

static void assert_all_classes_ios6_allowed(CFTypeRef obj) {
    if (!obj) return;
    CFTypeID tid = CFGetTypeID(obj);
    if (tid == CFDictionaryGetTypeID()) {
        CFDictionaryRef d = (CFDictionaryRef)obj;
        char cls[128] = {0};
        if (cfstr_to_cstr(dict_get_cstr_key(d, "$class"), cls, sizeof(cls))) {
            if (!siri2_sa_is_ios6_class(cls)) {
                fprintf(stderr, "FAIL: non-iOS6 class leaked: %s\n", cls);
                abort();
            }
        }
        CFIndex n = CFDictionaryGetCount(d);
        if (n > 0) {
            const void **keys = malloc((size_t)n * sizeof(void *));
            const void **vals = malloc((size_t)n * sizeof(void *));
            assert(keys && vals);
            CFDictionaryGetKeysAndValues(d, keys, vals);
            for (CFIndex i = 0; i < n; i++) {
                assert_all_classes_ios6_allowed((CFTypeRef)vals[i]);
            }
            free(keys);
            free(vals);
        }
    } else if (tid == CFArrayGetTypeID()) {
        CFArrayRef arr = (CFArrayRef)obj;
        for (CFIndex i = 0; i < CFArrayGetCount(arr); i++) {
            assert_all_classes_ios6_allowed(CFArrayGetValueAtIndex(arr, i));
        }
    }
}

static void expect_class(CFDictionaryRef d, const char *expected) {
    char cls[128] = {0};
    assert(d != NULL);
    assert(cfstr_to_cstr(dict_get_cstr_key(d, "$class"), cls, sizeof(cls)));
    if (strcmp(cls, expected) != 0) {
        fprintf(stderr, "FAIL: expected $class=%s got %s\n", expected, cls);
        abort();
    }
}

int main(void) {
    /* Suite 0: Allowlist integrity */
    assert(siri2_sa_allowlist_count() == SIRI2_SA_IOS6_CLASS_COUNT);
    for (size_t i = 1; i < ALLOWLIST_LEN; i++) {
        assert(strcmp(kIOS6SAObjectsAllowlist[i - 1], kIOS6SAObjectsAllowlist[i]) < 0);
    }
    assert(siri2_sa_is_ios6_class("SAUIAddViews"));
    assert(siri2_sa_is_ios6_class("SAStockSnippet"));
    assert(siri2_sa_is_ios6_class("SAWeatherForecastSnippet"));
    assert(siri2_sa_is_ios6_class("SAUIAppPunchOut"));
    assert(!siri2_sa_is_ios6_class("SAWebSnippet"));
    assert(!siri2_sa_is_ios6_class("SAUILaunchAppWithParameters"));
    assert(!siri2_sa_is_ios6_class(""));
    assert(!siri2_sa_is_ios6_class(NULL));

    /* Suite 1: Weather (SAWeatherTVObject, SAWeatherCurrentConditions feelsLike, SAWeatherAirQualitySnippet) */
    {
        CFMutableDictionaryRef cc = mk_mut_dict();
        dict_set_cstr_val(cc, "$class", "SAWeatherCurrentConditions");
        dict_set_cstr_val(cc, "temperature", "72");

        CFMutableDictionaryRef tv = mk_mut_dict();
        dict_set_cstr_val(tv, "$class", "SAWeatherTVObject");
        dict_set_cstr_key(tv, "currentConditions", cc);

        siri2_sa_map_stats_t st = {0};
        CFDictionaryRef out = siri2_sa_downmap_dict(tv, &st);
        expect_class(out, "SAWeatherObject");
        assert(st.downmapped_explicit == 1);
        assert(st.fixups_applied == 1);
        CFDictionaryRef out_cc = (CFDictionaryRef)dict_get_cstr_key(out, "currentConditions");
        char fl[16] = {0};
        assert(cfstr_to_cstr(dict_get_cstr_key(out_cc, "feelsLike"), fl, sizeof(fl)));
        assert(strcmp(fl, "72") == 0);
        assert_all_classes_ios6_allowed(out);
        CFRelease(out); CFRelease(tv); CFRelease(cc);

        /* Air quality snippet */
        CFMutableDictionaryRef pol = mk_mut_dict();
        dict_set_cstr_val(pol, "$class", "SAWeatherPollutant");
        dict_set_cstr_val(pol, "name", "PM2.5");
        int v = 12;
        CFNumberRef amt = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &v);
        dict_set_cstr_key(pol, "amount", amt);
        CFMutableArrayRef polls = mk_mut_array();
        CFArrayAppendValue(polls, pol);

        CFMutableDictionaryRef aqo = mk_mut_dict();
        dict_set_cstr_val(aqo, "$class", "SAWeatherAirQualityObject");
        int aqi_v = 35;
        CFNumberRef aqi_n = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &aqi_v);
        dict_set_cstr_key(aqo, "airQualityIndex", aqi_n);
        dict_set_cstr_val(aqo, "localizedCategoryName", "Good");
        dict_set_cstr_key(aqo, "pollutants", polls);
        CFMutableArrayRef aqs = mk_mut_array();
        CFArrayAppendValue(aqs, aqo);

        CFMutableDictionaryRef aqsnp = mk_mut_dict();
        dict_set_cstr_val(aqsnp, "$class", "SAWeatherAirQualitySnippet");
        dict_set_cstr_val(aqsnp, "title", "Cupertino Air Quality");
        dict_set_cstr_key(aqsnp, "aceAirQualities", aqs);

        CFDictionaryRef aq_out = siri2_sa_downmap_dict(aqsnp, NULL);
        expect_class(aq_out, "SAAnswerSnippet");
        assert_all_classes_ios6_allowed(aq_out);
        CFRelease(aq_out); CFRelease(aqsnp); CFRelease(aqs); CFRelease(aqo);
        CFRelease(aqi_n); CFRelease(polls); CFRelease(pol); CFRelease(amt);
    }

    /* Suite 2: Stocks (SAStockSnippet + SAStockObject pass-through + nested punchout sanitization) */
    {
        CFMutableDictionaryRef stk = mk_mut_dict();
        dict_set_cstr_val(stk, "$class", "SAStockObject");
        dict_set_cstr_val(stk, "symbol", "AAPL");
        dict_set_cstr_val(stk, "name", "Apple Inc.");
        CFMutableArrayRef stks = mk_mut_array();
        CFArrayAppendValue(stks, stk);

        CFMutableDictionaryRef snip = mk_mut_dict();
        dict_set_cstr_val(snip, "$class", "SAStockSnippet");
        dict_set_cstr_key(snip, "stocks", stks);

        siri2_sa_map_stats_t st = {0};
        CFDictionaryRef out = siri2_sa_downmap_dict(snip, &st);
        expect_class(out, "SAStockSnippet");
        assert(st.passed_through == 2);
        assert_all_classes_ios6_allowed(out);
        CFRelease(out); CFRelease(snip); CFRelease(stks); CFRelease(stk);
    }

    /* Suite 3: Timer (SATimerShowAndPerformTimerAction unwrap + SATimerTimerShow) */
    {
        CFMutableDictionaryRef inner = mk_mut_dict();
        dict_set_cstr_val(inner, "$class", "SATimerSet");
        CFMutableDictionaryRef wrap = mk_mut_dict();
        dict_set_cstr_val(wrap, "$class", "SATimerShowAndPerformTimerAction");
        dict_set_cstr_key(wrap, "timerAction", inner);
        siri2_sa_map_stats_t st = {0};
        CFDictionaryRef out = siri2_sa_downmap_dict(wrap, &st);
        expect_class(out, "SATimerSet");
        assert(st.unwrapped == 1);
        assert_all_classes_ios6_allowed(out);
        CFRelease(out); CFRelease(wrap); CFRelease(inner);

        CFMutableDictionaryRef ts = mk_mut_dict();
        dict_set_cstr_val(ts, "$class", "SATimerTimerShow");
        CFDictionaryRef ts_out = siri2_sa_downmap_dict(ts, NULL);
        expect_class(ts_out, "SATimerSnippet");
        assert_all_classes_ios6_allowed(ts_out);
        CFRelease(ts_out); CFRelease(ts);
    }

    /* Suite 4: Alarm (unwrap, SAAlarmAlarmShow, SAAlarmAceAlarmWrap, SAAlarmUpdate modifications[]) */
    {
        CFMutableDictionaryRef mod = mk_mut_dict();
        dict_set_cstr_val(mod, "$class", "SAAlarmAlarmModification");
        dict_set_cstr_val(mod, "label", "Wake up");
        int hr = 7;
        CFNumberRef hr_n = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &hr);
        dict_set_cstr_key(mod, "hour", hr_n);
        CFMutableArrayRef mods = mk_mut_array();
        CFArrayAppendValue(mods, mod);

        CFMutableDictionaryRef upd = mk_mut_dict();
        dict_set_cstr_val(upd, "$class", "SAAlarmUpdate");
        dict_set_cstr_key(upd, "modifications", mods);

        siri2_sa_map_stats_t st = {0};
        CFDictionaryRef out = siri2_sa_downmap_dict(upd, &st);
        expect_class(out, "SAAlarmUpdate");
        assert(st.fixups_applied == 1);
        assert(dict_get_cstr_key(out, "modifications") == NULL);
        char lbuf[32] = {0};
        assert(cfstr_to_cstr(dict_get_cstr_key(out, "label"), lbuf, sizeof(lbuf)));
        assert(strcmp(lbuf, "Wake up") == 0);
        assert_all_classes_ios6_allowed(out);
        CFRelease(out); CFRelease(upd); CFRelease(mods); CFRelease(mod); CFRelease(hr_n);

        CFMutableDictionaryRef aw = mk_mut_dict();
        dict_set_cstr_val(aw, "$class", "SAAlarmAceAlarmWrap");
        dict_set_cstr_val(aw, "identifier", "alarm-1");
        CFDictionaryRef aw_out = siri2_sa_downmap_dict(aw, NULL);
        expect_class(aw_out, "SAAlarmObject");
        assert_all_classes_ios6_allowed(aw_out);
        CFRelease(aw_out); CFRelease(aw);

        CFMutableDictionaryRef ash = mk_mut_dict();
        dict_set_cstr_val(ash, "$class", "SAAlarmAlarmShow");
        CFDictionaryRef ash_out = siri2_sa_downmap_dict(ash, NULL);
        expect_class(ash_out, "SAAlarmSnippet");
        assert_all_classes_ios6_allowed(ash_out);
        CFRelease(ash_out); CFRelease(ash);
    }

    /* Suite 5: SMS (SASmsSearch fixup, SAUIShowSmsMessage, SASmsGroupSearch) */
    {
        CFMutableDictionaryRef sms = mk_mut_dict();
        dict_set_cstr_val(sms, "$class", "SASmsSearch");
        CFMutableArrayRef recs = mk_mut_array();
        CFStringRef alice = cfstr("Alice");
        CFArrayAppendValue(recs, alice);
        dict_set_cstr_key(sms, "recipients", recs);
        CFDictionaryRef out = siri2_sa_downmap_dict(sms, NULL);
        expect_class(out, "SASmsSearch");
        char rbuf[32] = {0};
        assert(cfstr_to_cstr(dict_get_cstr_key(out, "recipient"), rbuf, sizeof(rbuf)));
        assert(strcmp(rbuf, "Alice") == 0);
        assert_all_classes_ios6_allowed(out);
        CFRelease(out); CFRelease(alice); CFRelease(recs); CFRelease(sms);

        CFMutableDictionaryRef msg = mk_mut_dict();
        dict_set_cstr_val(msg, "$class", "SASmsSms");
        dict_set_cstr_val(msg, "message", "On my way");
        CFMutableDictionaryRef show = mk_mut_dict();
        dict_set_cstr_val(show, "$class", "SAUIShowSmsMessage");
        dict_set_cstr_key(show, "sms", msg);
        CFDictionaryRef show_out = siri2_sa_downmap_dict(show, NULL);
        expect_class(show_out, "SASmsSnippet");
        CFArrayRef smss = (CFArrayRef)dict_get_cstr_key(show_out, "smss");
        assert(smss && CFArrayGetCount(smss) == 1);
        assert_all_classes_ios6_allowed(show_out);
        CFRelease(show_out); CFRelease(show); CFRelease(msg);

        CFMutableDictionaryRef grp = mk_mut_dict();
        dict_set_cstr_val(grp, "$class", "SASmsGroupSearch");
        CFDictionaryRef grp_out = siri2_sa_downmap_dict(grp, NULL);
        expect_class(grp_out, "SASmsSearch");
        assert_all_classes_ios6_allowed(grp_out);
        CFRelease(grp_out); CFRelease(grp);
    }

    /* Suite 6: Phone (SAPhoneCallEmergencySnippet, SAPhoneSearch contacts[0], SAPhoneVoiceMailSnippet) */
    {
        CFMutableDictionaryRef em = mk_mut_dict();
        dict_set_cstr_val(em, "$class", "SAPhoneCallEmergencySnippet");
        CFDictionaryRef em_out = siri2_sa_downmap_dict(em, NULL);
        expect_class(em_out, "SAPhoneCallSnippet");
        assert_all_classes_ios6_allowed(em_out);
        CFRelease(em_out); CFRelease(em);

        CFMutableDictionaryRef vm_item = mk_mut_dict();
        dict_set_cstr_val(vm_item, "$class", "SAPhoneVoiceMail");
        int secs = 18;
        CFNumberRef sec_n = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &secs);
        dict_set_cstr_key(vm_item, "length", sec_n);
        CFMutableArrayRef calls = mk_mut_array();
        CFArrayAppendValue(calls, vm_item);
        CFMutableDictionaryRef vms = mk_mut_dict();
        dict_set_cstr_val(vms, "$class", "SAPhoneVoiceMailSnippet");
        dict_set_cstr_key(vms, "calls", calls);
        CFDictionaryRef vm_out = siri2_sa_downmap_dict(vms, NULL);
        expect_class(vm_out, "SAAnswerSnippet");
        assert_all_classes_ios6_allowed(vm_out);
        CFRelease(vm_out); CFRelease(vms); CFRelease(calls); CFRelease(vm_item); CFRelease(sec_n);
    }

    /* Suite 7: PunchOut (SAUIAppPunchOut, SAUILaunchAppWithParameters, SAUIDialogPunchout, SAUIDelayedConfirmationView) */
    {
        CFMutableDictionaryRef lp = mk_mut_dict();
        dict_set_cstr_val(lp, "$class", "SAUILaunchAppWithParameters");
        dict_set_cstr_val(lp, "appBundleId", "com.apple.Maps");
        CFDictionaryRef lp_out = siri2_sa_downmap_dict(lp, NULL);
        expect_class(lp_out, "SAUIAppPunchOut");
        char bbuf[64] = {0};
        assert(cfstr_to_cstr(dict_get_cstr_key(lp_out, "bundleId"), bbuf, sizeof(bbuf)));
        assert(strcmp(bbuf, "com.apple.Maps") == 0);
        assert_all_classes_ios6_allowed(lp_out);
        CFRelease(lp_out); CFRelease(lp);

        CFMutableDictionaryRef dc = mk_mut_dict();
        dict_set_cstr_val(dc, "$class", "SAUIDelayedConfirmationView");
        dict_set_cstr_val(dc, "title", "Send message?");
        CFDictionaryRef dc_out = siri2_sa_downmap_dict(dc, NULL);
        expect_class(dc_out, "SAUIConfirmationView");
        assert_all_classes_ios6_allowed(dc_out);
        CFRelease(dc_out); CFRelease(dc);
    }

    /* Suite 8: Web & Answers (SAAnswerDomainObjectSnippet with Dictionary + Summary propertyGroups, SAWebSnippet + Safari punchOut, bplist round-trip) */
    {
        /* Dictionary structured answer */
        CFMutableDictionaryRef de = mk_mut_dict();
        dict_set_cstr_val(de, "$class", "SAAnswerDefinitionEntry");
        dict_set_cstr_val(de, "definition", "A small handheld computer");
        CFMutableArrayRef des = mk_mut_array();
        CFArrayAppendValue(des, de);

        CFMutableDictionaryRef dg = mk_mut_dict();
        dict_set_cstr_val(dg, "$class", "SAAnswerDefinitionGroup");
        dict_set_cstr_val(dg, "partOfSpeech", "noun");
        dict_set_cstr_key(dg, "definitionEntries", des);
        CFMutableArrayRef dgs = mk_mut_array();
        CFArrayAppendValue(dgs, dg);

        CFMutableDictionaryRef dict_ans = mk_mut_dict();
        dict_set_cstr_val(dict_ans, "$class", "SAAnswerDictionaryStructuredAnswer");
        dict_set_cstr_val(dict_ans, "word", "smartphone");
        dict_set_cstr_key(dict_ans, "definitionGroups", dgs);
        CFMutableArrayRef sas = mk_mut_array();
        CFArrayAppendValue(sas, dict_ans);

        CFMutableDictionaryRef dom = mk_mut_dict();
        dict_set_cstr_val(dom, "$class", "SAAnswerDomainObject");
        dict_set_cstr_key(dom, "structuredAnswers", sas);
        CFMutableArrayRef anss = mk_mut_array();
        CFArrayAppendValue(anss, dom);

        CFMutableDictionaryRef snip = mk_mut_dict();
        dict_set_cstr_val(snip, "$class", "SAAnswerDomainObjectSnippet");
        dict_set_cstr_key(snip, "answers", anss);

        CFDictionaryRef out = siri2_sa_downmap_dict(snip, NULL);
        expect_class(out, "SAAnswerSnippet");
        assert_all_classes_ios6_allowed(out);
        CFArrayRef oa = (CFArrayRef)dict_get_cstr_key(out, "answers");
        assert(oa && CFArrayGetCount(oa) == 1);
        CFDictionaryRef ao = (CFDictionaryRef)CFArrayGetValueAtIndex(oa, 0);
        expect_class(ao, "SAAnswerObject");
        CFArrayRef lines = (CFArrayRef)dict_get_cstr_key(ao, "lines");
        assert(lines && CFArrayGetCount(lines) == 1);
        CFRelease(out); CFRelease(snip); CFRelease(anss); CFRelease(dom);
        CFRelease(sas); CFRelease(dict_ans); CFRelease(dgs); CFRelease(dg);
        CFRelease(des); CFRelease(de);

        /* Web snippet -> SAAnswerSnippet + Safari SAUIAppPunchOut + bplist round-trip */
        CFMutableDictionaryRef wr = mk_mut_dict();
        dict_set_cstr_val(wr, "$class", "SAWebWebResult");
        dict_set_cstr_val(wr, "title", "Apple");
        dict_set_cstr_val(wr, "descriptionText", "Official site");
        dict_set_cstr_val(wr, "url", "https://www.apple.com");
        CFMutableArrayRef wrs = mk_mut_array();
        CFArrayAppendValue(wrs, wr);

        CFMutableDictionaryRef wsr = mk_mut_dict();
        dict_set_cstr_val(wsr, "$class", "SAWebWebSearchResult");
        dict_set_cstr_key(wsr, "webResults", wrs);

        CFMutableDictionaryRef wo = mk_mut_dict();
        dict_set_cstr_val(wo, "$class", "SAWebObject");
        dict_set_cstr_key(wo, "results", wsr);

        CFMutableDictionaryRef ws = mk_mut_dict();
        dict_set_cstr_val(ws, "$class", "SAWebSnippet");
        dict_set_cstr_key(ws, "webSearch", wo);

        CFDataRef raw_bp = CFPropertyListCreateData(
            kCFAllocatorDefault, ws, kCFPropertyListBinaryFormat_v1_0, 0, NULL);
        assert(raw_bp != NULL);
        siri2_sa_map_stats_t st = {0};
        CFDataRef mapped_bp = siri2_sa_downmap_bplist(raw_bp, &st);
        assert(mapped_bp != NULL);
        CFPropertyListRef decoded = CFPropertyListCreateWithData(
            kCFAllocatorDefault, mapped_bp, kCFPropertyListImmutable, NULL, NULL);
        assert(decoded && CFGetTypeID(decoded) == CFDictionaryGetTypeID());
        expect_class((CFDictionaryRef)decoded, "SAAnswerSnippet");
        CFDictionaryRef po = (CFDictionaryRef)dict_get_cstr_key((CFDictionaryRef)decoded, "answerPunchOut");
        expect_class(po, "SAUIAppPunchOut");
        assert_all_classes_ios6_allowed(decoded);

        CFRelease(decoded); CFRelease(mapped_bp); CFRelease(raw_bp);
        CFRelease(ws); CFRelease(wo); CFRelease(wsr); CFRelease(wrs); CFRelease(wr);
    }

    printf("PASS: siri2_sa_mapper host unit tests (all 8 domains + 381-class allowlist + bplist round-trip)\n");
    return 0;
}
#endif /* SIRI2_SA_MAPPER_TEST */
