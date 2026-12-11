#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <mach-o/dyld.h>

extern mach_port_t bootstrap_port;
extern int bootstrap_check_in(mach_port_t bp, const char *service_name, mach_port_t *sp);
extern int bootstrap_look_up(mach_port_t bp, const char *service_name, mach_port_t *sp);
extern char *container_system_path_for_identifier(const char *ident, uint64_t *err);
extern int proc_pidpath(int pid, void *buf, uint32_t bufsize);
extern char *strdup(const char *s);

static void h2log(const char *msg);

static char *shim_container_system_path(const char *ident, uint64_t *err) {
    char b[256];
    const char *path = "/private/var/mobile/Library/FairPlay";
    if (err) *err = 1; /* CONTAINER_QUERY_SUCCESS = 1 */
    snprintf(b, sizeof(b), "container_system_path_for_identifier(%s) -> %s", ident ? ident : "(null)", path);
    h2log(b);
    return strdup(path);
}

static int shim_proc_pidpath(int pid, void *buf, uint32_t bufsize) {
    int r = proc_pidpath(pid, buf, bufsize);
    char b[256];
    snprintf(b, sizeof(b), "proc_pidpath(%d) -> %d (%s)", pid, r, (r > 0 && buf) ? (char *)buf : "");
    h2log(b);
    if (r <= 0 && buf && bufsize >= 32) {
        static const char ld[] = "/usr/libexec/lockdownd";
        memcpy(buf, ld, sizeof(ld));
        return (int)(sizeof(ld) - 1);
    }
    return r;
}

static void h2log(const char *msg) {
    int fd = open("/private/var/tmp/skeuse_fph2.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd >= 0) {
        char b[512];
        int n = snprintf(b, sizeof(b), "[fpH2:%d] %s\n", (int)getpid(), msg);
        if (n > 0) (void)write(fd, b, (size_t)n);
        close(fd);
    }
}

/* iOS 6 launchd MIG bootstrap_check_in (msgh_id = 402) and look_up2 (msgh_id = 404) */
#pragma pack(push, 4)
typedef struct {
    mach_msg_header_t Head;
    NDR_record_t NDR;
    uint32_t name_offset;
    uint32_t name_cnt;
    char name[128];
} mig_checkin_req_t;

typedef struct {
    mach_msg_header_t Head;
    mach_msg_body_t msgh_body;
    mach_msg_port_descriptor_t service_port;
    mach_msg_trailer_t trailer;
} mig_port_rep_t;

typedef struct {
    mach_msg_header_t Head;
    NDR_record_t NDR;
    kern_return_t RetCode;
    mach_msg_trailer_t trailer;
} mig_err_rep_t;

typedef struct {
    mach_msg_header_t Head;
    NDR_record_t NDR;
    uint32_t name_offset;
    uint32_t name_cnt;
    char name[128];
    uint32_t target_pid;
    uint64_t flags;
} mig_lookup2_req_t;
#pragma pack(pop)

static int ios6_bootstrap_check_in(mach_port_t bp, const char *name, mach_port_t *sp) {
    char b[256];
    /* First try native (in case it ever works) */
    if (!bp) bp = bootstrap_port;
    size_t len = name ? strlen(name) : 0;
    if (len >= 127) len = 127;

    /* Try msgh_id = 402 (iOS 6 launchd vproc_mig_check_in2 / bootstrap_check_in) */
    uint8_t buf[512];
    memset(buf, 0, sizeof(buf));
    mig_checkin_req_t *req = (mig_checkin_req_t *)buf;
    req->Head.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE);
    req->Head.msgh_remote_port = bp;
    req->Head.msgh_local_port = mig_get_reply_port();
    req->Head.msgh_id = 402;
    req->NDR = NDR_record;
    /* iOS 6 launchd msgh_id=402: 24 hdr + 8 NDR + 128 name + 8 flags = 0xa8 (168) */
    uint8_t *p = buf + 0x20;
    if (name) memcpy(p, name, len + 1);
    mach_msg_size_t send_sz = 0xa8;
    req->Head.msgh_size = send_sz;

    kern_return_t kr = mach_msg(&req->Head, MACH_SEND_MSG | MACH_RCV_MSG | MACH_MSG_OPTION_NONE,
                                send_sz, sizeof(buf), req->Head.msgh_local_port,
                                MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
    if (kr == KERN_SUCCESS) {
        if (req->Head.msgh_bits & MACH_MSGH_BITS_COMPLEX) {
            mig_port_rep_t *rep = (mig_port_rep_t *)buf;
            if (sp) *sp = rep->service_port.name;
            snprintf(b, sizeof(b), "ios6_bootstrap_check_in(%s) -> OK port=0x%x (id=%d)", name ? name : "?", sp ? *sp : 0, rep->Head.msgh_id);
            h2log(b);
            return 0;
        } else {
            mig_err_rep_t *er = (mig_err_rep_t *)buf;
            snprintf(b, sizeof(b), "ios6_bootstrap_check_in(%s) -> err=%d (0x%x, id=%d)", name ? name : "?", er->RetCode, er->RetCode, er->Head.msgh_id);
            h2log(b);
            return er->RetCode;
        }
    }
    snprintf(b, sizeof(b), "ios6_bootstrap_check_in(%s) -> mach_msg kr=0x%x", name ? name : "?", kr);
    h2log(b);
    return kr;
}

static int ios6_bootstrap_look_up(mach_port_t bp, const char *name, mach_port_t *sp) {
    char b[256];
    if (!bp) bp = bootstrap_port;
    size_t len = name ? strlen(name) : 0;
    if (len >= 127) len = 127;

    uint8_t buf[512];
    memset(buf, 0, sizeof(buf));
    mach_msg_header_t *hdr = (mach_msg_header_t *)buf;
    hdr->msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE);
    hdr->msgh_remote_port = bp;
    hdr->msgh_local_port = mig_get_reply_port();
    hdr->msgh_id = 404; /* look_up2 */
    NDR_record_t *ndr = (NDR_record_t *)(buf + sizeof(mach_msg_header_t));
    *ndr = NDR_record;
    /* iOS 6 launchd msgh_id=404 (look_up2): 0xbc (188) bytes */
    uint8_t *p = buf + 0x20;
    if (name) memcpy(p, name, len + 1);
    mach_msg_size_t send_sz = 0xbc;
    hdr->msgh_size = send_sz;

    kern_return_t kr = mach_msg(hdr, MACH_SEND_MSG | MACH_RCV_MSG | MACH_MSG_OPTION_NONE,
                                send_sz, sizeof(buf), hdr->msgh_local_port,
                                MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
    if (kr == KERN_SUCCESS) {
        if (hdr->msgh_bits & MACH_MSGH_BITS_COMPLEX) {
            mig_port_rep_t *rep = (mig_port_rep_t *)buf;
            if (sp) *sp = rep->service_port.name;
            snprintf(b, sizeof(b), "ios6_bootstrap_look_up(%s) -> OK port=0x%x", name ? name : "?", sp ? *sp : 0);
            h2log(b);
            return 0;
        } else {
            mig_err_rep_t *er = (mig_err_rep_t *)buf;
            snprintf(b, sizeof(b), "ios6_bootstrap_look_up(%s) -> err=%d", name ? name : "?", er->RetCode);
            h2log(b);
            return er->RetCode;
        }
    }
    snprintf(b, sizeof(b), "ios6_bootstrap_look_up(%s) -> kr=0x%x", name ? name : "?", kr);
    h2log(b);
    return kr;
}

static void patch64_slot(intptr_t slide, uint64_t vmaddr, uint64_t addend, void *orig_fn, void *new_fn, const char *label) {
    uint64_t *slot = (uint64_t *)((uintptr_t)slide + (uintptr_t)vmaddr);
    uint64_t expected = (uint64_t)(uintptr_t)orig_fn + addend;
    char b[256];
    if (*slot == expected) {
        *slot = (uint64_t)(uintptr_t)new_fn + addend;
        snprintf(b, sizeof(b), "patched %s @ 0x%llx OK", label, (unsigned long long)vmaddr);
    } else {
        snprintf(b, sizeof(b), "MISMATCH %s @ 0x%llx got=0x%llx exp=0x%llx", label, (unsigned long long)vmaddr,
                 (unsigned long long)*slot, (unsigned long long)expected);
    }
    h2log(b);
}

__attribute__((constructor))
static void fph2_shim_init(void) {
    h2log("fph2_shim_init starting");
    intptr_t slide = _dyld_get_image_vmaddr_slide(0);
    patch64_slot(slide, 0x1011864E8ULL, 0x7F75CF8FULL, (void *)bootstrap_check_in, (void *)ios6_bootstrap_check_in, "bootstrap_check_in");
    patch64_slot(slide, 0x10118C950ULL, 0x2ULL,        (void *)bootstrap_look_up,  (void *)ios6_bootstrap_look_up,  "bootstrap_look_up");
    patch64_slot(slide, 0x101185EE0ULL, 0x33091256ULL, (void *)container_system_path_for_identifier, (void *)shim_container_system_path, "container_system_path");
    patch64_slot(slide, 0x101189C78ULL, 0x1468D90BULL, (void *)proc_pidpath,       (void *)shim_proc_pidpath,       "proc_pidpath");
}
