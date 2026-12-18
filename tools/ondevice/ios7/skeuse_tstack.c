// tstack <pid>: per-thread run state and user pc/lr/sp plus an fp-chain walk, for hung processes
#include <mach/mach.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

extern kern_return_t task_for_pid(mach_port_t, int, mach_port_t *);
extern kern_return_t mach_vm_read_overwrite(vm_map_t, uint64_t, uint64_t, uint64_t, uint64_t *);

int main(int argc, char **argv)
{
    if (argc < 2) return 1;
    setvbuf(stdout, 0, _IONBF, 0);
    mach_port_t t = 0;
    kern_return_t kr = task_for_pid(mach_task_self(), atoi(argv[1]), &t);
    if (kr) { printf("task_for_pid %d\n", kr); return 1; }
    thread_act_array_t th; mach_msg_type_number_t n = 0;
    kr = task_threads(t, &th, &n);
    if (kr) { printf("task_threads %d\n", kr); return 1; }
    printf("threads %u\n", n);
    for (unsigned i = 0; i < n; i++) {
        thread_basic_info_data_t bi; mach_msg_type_number_t c = THREAD_BASIC_INFO_COUNT;
        int ok = thread_info(th[i], THREAD_BASIC_INFO, (thread_info_t)&bi, &c);
        arm_thread_state_t s; mach_msg_type_number_t sc = ARM_THREAD_STATE_COUNT;
        int ok2 = thread_get_state(th[i], ARM_THREAD_STATE, (thread_state_t)&s, &sc);
        printf("T%u info=%d state=%d flags=%d susp=%d cpu=%d sleep=%d", i, ok, ok ? 0 : bi.run_state, ok ? 0 : bi.flags,
               ok ? 0 : bi.suspend_count, ok ? 0 : bi.cpu_usage, ok ? 0 : bi.sleep_time);
        if (ok2) { printf(" get_state=%d\n", ok2); continue; }
        uint32_t fp = s.__r[7];
        printf("\n  pc=%08x lr=%08x sp=%08x fp=%08x\n  r0-5=%08x %08x %08x %08x %08x %08x\n  bt:", s.__pc, s.__lr, s.__sp, fp, s.__r[0], s.__r[1], s.__r[2], s.__r[3], s.__r[4], s.__r[5]);
        for (int d = 0; d < 24 && fp; d++) {
            uint32_t fr[2]; uint64_t got = 0;
            if (mach_vm_read_overwrite(t, fp, 8, (uint64_t)(uintptr_t)fr, &got) || got != 8) break;
            printf(" %08x", fr[1]);
            if (fr[0] <= fp) break;
            fp = fr[0];
        }
        printf("\n");
    }
    return 0;
}
