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

/* iOS 6.1.4 CoreTelephony XPC replies for a device with no modem. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef R21C_IOS6
/* Public C ABI declarations for the SDK-less armv7s build. */
typedef void *xpc_object_t;
typedef xpc_object_t xpc_connection_t;
typedef struct dispatch_queue_s *dispatch_queue_t;
typedef const struct _xpc_type_s *xpc_type_t;
typedef void (^xpc_handler_t)(xpc_object_t);

extern const struct _xpc_type_s _xpc_type_bool, _xpc_type_connection;
extern const struct _xpc_type_s _xpc_type_dictionary, _xpc_type_error;
extern const struct _xpc_type_s _xpc_type_int64, _xpc_type_string;
#define XPC_TYPE_BOOL        (&_xpc_type_bool)
#define XPC_TYPE_CONNECTION  (&_xpc_type_connection)
#define XPC_TYPE_DICTIONARY  (&_xpc_type_dictionary)
#define XPC_TYPE_ERROR       (&_xpc_type_error)
#define XPC_TYPE_INT64       (&_xpc_type_int64)
#define XPC_TYPE_STRING      (&_xpc_type_string)
#define XPC_CONNECTION_MACH_SERVICE_LISTENER (1ULL << 0)

extern int strcmp(const char *, const char *);
extern void _exit(int) __attribute__((noreturn));
extern void dispatch_main(void) __attribute__((noreturn));
extern xpc_connection_t xpc_connection_create_mach_service(const char *, dispatch_queue_t, uint64_t);
extern void xpc_connection_set_event_handler(xpc_connection_t, xpc_handler_t);
extern void xpc_connection_resume(xpc_connection_t);
extern void xpc_connection_send_message(xpc_connection_t, xpc_object_t);
extern xpc_connection_t xpc_dictionary_get_remote_connection(xpc_object_t);
extern xpc_object_t xpc_dictionary_create_reply(xpc_object_t);
extern xpc_type_t xpc_get_type(xpc_object_t);
extern xpc_object_t xpc_dictionary_get_value(xpc_object_t, const char *);
extern size_t xpc_dictionary_get_count(xpc_object_t);
extern int64_t xpc_dictionary_get_int64(xpc_object_t, const char *);
extern size_t xpc_string_get_length(xpc_object_t);
extern const char *xpc_string_get_string_ptr(xpc_object_t);
extern xpc_object_t xpc_array_create(const xpc_object_t *, size_t);
extern void xpc_dictionary_set_value(xpc_object_t, const char *, xpc_object_t);
extern void xpc_dictionary_set_bool(xpc_object_t, const char *, bool);
extern void xpc_dictionary_set_int64(xpc_object_t, const char *, int64_t);
extern void xpc_release(xpc_object_t);

#else
#include <string.h>
#include <xpc/xpc.h>
#endif

/* Darwin errno values in the shim's kError replies. The stock clients may
 * use their missing-result defaults without consulting kError. */
enum {
    CT_NO_DEVICE = 19,
    CT_INVALID = 22,
    CT_NO_MEMORY = 12,
    CT_UNSUPPORTED = 45,
    CT_SIM_NOT_INSERTED = 0,
    CT_REG_NOT_REGISTERED = 1,
    CT_SIGNAL_UNAVAILABLE = -113,
    CT_NO_CONTEXT_ID = -1,
    CT_MAX_REQUEST_KEYS = 32,
    CT_MAX_REQUEST_NAME = 80
};

enum result_kind {
    NO_DEVICE,
    UNSUPPORTED,
    INT64,
    BOOLEAN,
    EMPTY_ARRAY,
    SIGNAL
};

struct property {
    const char *name;
    enum result_kind result;
    int64_t value;
};

static const struct property registration[] = {
    {"kRegistrationStatus", INT64, CT_REG_NOT_REGISTERED},
    {"kRegistrationSignalStrength", SIGNAL, CT_SIGNAL_UNAVAILABLE},
    {"kRegistrationSignalStrengthPercent", INT64, 0},
    {"kRegistrationSignalStrengthGraded", INT64, 0},
    {"kRegistrationIsDataAttached", BOOLEAN, false},
    {"kRegistrationIsInHomeCountry", BOOLEAN, false},
    {"kRegistrationEmergencyCallBackMode", BOOLEAN, false},
    {"kRegistrationRAT", INT64, 0},
    {"kRegistrationNetworkList", EMPTY_ARRAY, 0},
    {"kRegistrationOperatorName", NO_DEVICE, 0},
    {"kRegistrationAbbrevOperatorName", NO_DEVICE, 0},
    {"kRegistrationProviderName", NO_DEVICE, 0},
    {"kRegistrationMCC", NO_DEVICE, 0},
    {"kRegistrationMNC", NO_DEVICE, 0},
    {"kRegistrationIsoCountryCode", NO_DEVICE, 0},
    {"kRegistrationServingPLMN", NO_DEVICE, 0},
    {"kRegistrationActiveWirelessTech", NO_DEVICE, 0},
};

static const struct property subscriber[] = {
    {"kSubscriberIccid", NO_DEVICE, 0},
    {"kSubscriberImsi", NO_DEVICE, 0},
    {"kSubscriberMcc", NO_DEVICE, 0},
    {"kSubscriberLastKnownMcc", NO_DEVICE, 0},
    {"kSubscriberMnc", NO_DEVICE, 0},
    {"kSubscriberGid1", NO_DEVICE, 0},
    {"kSubscriberGid2", NO_DEVICE, 0},
    {"kSubscriberPinRetryCount", NO_DEVICE, 0},
    {"kSubscriberPukRetryCount", NO_DEVICE, 0},
};

static const struct property packet[] = {
    {"kPacketContextCount", INT64, 0},
    {"kEnableCellularData", INT64, 0},
    {"kCellularDataDisallow", INT64, 1},
    {"kDataRoaming", INT64, 0},
    {"kTetheringEditing", INT64, 0},
};

#define COUNT(items) (sizeof(items) / sizeof((items)[0]))

static bool has_type(xpc_object_t object, xpc_type_t type)
{
    return object != NULL && xpc_get_type(object) == type;
}

static bool has_int64(xpc_object_t dictionary, const char *key)
{
    return has_type(xpc_dictionary_get_value(dictionary, key), XPC_TYPE_INT64);
}

static void set_error(xpc_object_t reply, int error)
{
    xpc_dictionary_set_int64(reply, "kError", error);
}

static void write_property(xpc_object_t reply, const struct property *property)
{
    switch (property->result) {
    case NO_DEVICE:
        set_error(reply, CT_NO_DEVICE);
        break;
    case UNSUPPORTED:
        set_error(reply, CT_UNSUPPORTED);
        break;
    case INT64:
        xpc_dictionary_set_int64(reply, property->name, property->value);
        break;
    case BOOLEAN:
        xpc_dictionary_set_bool(reply, property->name, property->value != 0);
        break;
    case EMPTY_ARRAY: {
        xpc_object_t array = xpc_array_create(NULL, 0);
        if (!array) {
            set_error(reply, CT_NO_MEMORY);
            break;
        }
        xpc_dictionary_set_value(reply, property->name, array);
        xpc_release(array);
        break;
    }
    case SIGNAL:
        xpc_dictionary_set_int64(reply, property->name, property->value);
        xpc_dictionary_set_int64(reply, "kRegistrationSignalStrengthPercent", 0);
        xpc_dictionary_set_int64(reply, "kRegistrationSignalStrengthGraded", 0);
        break;
    }
}

static void get_property(xpc_object_t request, xpc_object_t reply,
                         const struct property *properties, size_t count)
{
    const struct property *selected = NULL;
    for (size_t i = 0; i < count; ++i) {
        xpc_object_t tag = xpc_dictionary_get_value(request, properties[i].name);
        if (!tag)
            continue;
        if (selected || !(has_type(tag, XPC_TYPE_INT64) || has_type(tag, XPC_TYPE_BOOL))) {
            set_error(reply, CT_INVALID);
            return;
        }
        selected = &properties[i];
    }
    if (!selected) {
        set_error(reply, CT_UNSUPPORTED);
        return;
    }
    write_property(reply, selected);
}

struct direct_request {
    const char *name;
    const char *required_int;
    struct property result;
};

static const struct direct_request direct[] = {
    {"kSubscriberGetSimState", NULL, {"kSubscriberSimState", INT64, CT_SIM_NOT_INSERTED}},
    {"kSubscriberGetSimTrayStatus", NULL, {NULL, NO_DEVICE, 0}},
    {"kSubscriberGetMobileEquipmentInfo", NULL, {NULL, NO_DEVICE, 0}},
    {"kSubscriberPinUnlock", NULL, {NULL, NO_DEVICE, 0}},
    {"kSubscriberPukUnlock", NULL, {NULL, NO_DEVICE, 0}},
    {"kSubscriberAuthenticate", NULL, {NULL, NO_DEVICE, 0}},
    {"kPostponemenGetStatus", NULL, {NULL, NO_DEVICE, 0}},
    {"kPostponementGetStatus", NULL, {NULL, NO_DEVICE, 0}},
    {"kPostponementIssueTicket", NULL, {NULL, NO_DEVICE, 0}},
    {"kSubscriberIssueActivationTicket", NULL, {NULL, NO_DEVICE, 0}},
    {"kPacketGetActiveById", "kPacketContextIdentifer", {"kPacketStatus", INT64, 0}},
    {"kPacketGetActiveByService", "kPacketServiceType", {"kPacketStatus", INT64, 0}},
    {"kPacketSetActiveById", "kPacketContextIdentifer", {NULL, NO_DEVICE, 0}},
    {"kPacketSetActiveByService", "kPacketServiceType", {NULL, NO_DEVICE, 0}},
    {"kGetDataStatus", "kPacketContextIdentifer", {"kGetDataStatusInfo", EMPTY_ARRAY, 0}},
    {"kPacketSetProperty", NULL, {NULL, UNSUPPORTED, 0}},
};

static void populate_reply(xpc_object_t request, xpc_object_t reply)
{
    if (!has_type(request, XPC_TYPE_DICTIONARY) ||
        xpc_dictionary_get_count(request) > CT_MAX_REQUEST_KEYS) {
        set_error(reply, CT_INVALID);
        return;
    }
    xpc_object_t name = xpc_dictionary_get_value(request, "kRequest");
    if (!has_type(name, XPC_TYPE_STRING) ||
        xpc_string_get_length(name) == 0 ||
        xpc_string_get_length(name) > CT_MAX_REQUEST_NAME) {
        set_error(reply, CT_INVALID);
        return;
    }

    const char *command = xpc_string_get_string_ptr(name);
    // kWhois announces the client before queries. The modem-less state is shared.
    if (strcmp(command, "kPing") == 0 || strcmp(command, "kWhois") == 0)
        return;
    if (strcmp(command, "kRegisterNotification") == 0 ||
        strcmp(command, "kUnregisterNotification") == 0) {
        if (!has_int64(request, "kEvent") || xpc_dictionary_get_int64(request, "kEvent") < -1 ||
            xpc_dictionary_get_int64(request, "kEvent") > INT32_MAX)
            set_error(reply, CT_INVALID);
        return;
    }
    if (strcmp(command, "kRegistrationGetProperty") == 0) {
        get_property(request, reply, registration, COUNT(registration));
        return;
    }
    if (strcmp(command, "kSubscriberGetProperty") == 0) {
        get_property(request, reply, subscriber, COUNT(subscriber));
        return;
    }
    if (strcmp(command, "kPacketGetProperty") == 0) {
        get_property(request, reply, packet, COUNT(packet));
        return;
    }
    if (strcmp(command, "kRegistrationCopyInfo") == 0) {
        xpc_dictionary_set_int64(reply, "kRegistrationStatus", CT_REG_NOT_REGISTERED);
        xpc_dictionary_set_bool(reply, "kRegistrationIsInHomeCountry", false);
        xpc_dictionary_set_bool(reply, "kRegistrationCampOnly", false);
        return;
    }
    if (strcmp(command, "kPacketContextName") == 0) {
        bool by_id = has_int64(request, "kPacketContextIdentifer");
        bool by_service = has_int64(request, "kPacketServiceType");
        set_error(reply, by_id != by_service ? CT_NO_DEVICE : CT_INVALID);
        return;
    }

    for (size_t i = 0; i < COUNT(direct); ++i) {
        const struct direct_request *route = &direct[i];
        if (strcmp(command, route->name) != 0)
            continue;
        if (route->required_int && !has_int64(request, route->required_int)) {
            set_error(reply, CT_INVALID);
            return;
        }
        write_property(reply, &route->result);
        if (strcmp(command, "kPacketGetActiveByService") == 0)
            xpc_dictionary_set_int64(reply, "kPacketContextIdentifer", CT_NO_CONTEXT_ID);
        return;
    }
    set_error(reply, CT_UNSUPPORTED);
}

static void handle_message(xpc_object_t request)
{
    if (!has_type(request, XPC_TYPE_DICTIONARY))
        return;
    xpc_object_t reply = xpc_dictionary_create_reply(request);
    if (!reply)
        return; /* CT registration and some state changes are one-way. */
    xpc_connection_t peer = xpc_dictionary_get_remote_connection(request);
    if (peer) {
        populate_reply(request, reply);
        xpc_connection_send_message(peer, reply);
    }
    xpc_release(reply);
}

static void accept_peer(xpc_connection_t peer)
{
    xpc_connection_set_event_handler(peer, ^(xpc_object_t request) {
        handle_message(request);
    });
    xpc_connection_resume(peer);
}

#ifndef R21C_CTSHIM_TEST
int main(void)
{
    xpc_connection_t listener = xpc_connection_create_mach_service(
        "com.apple.commcenter.xpc", NULL, XPC_CONNECTION_MACH_SERVICE_LISTENER);
    if (!listener)
        return 1;
    xpc_connection_set_event_handler(listener, ^(xpc_object_t event) {
        if (has_type(event, XPC_TYPE_CONNECTION)) {
            accept_peer(event);
        } else if (has_type(event, XPC_TYPE_ERROR)) {
            _exit(1);
        }
    });
    xpc_connection_resume(listener);
    dispatch_main();
}
#endif
