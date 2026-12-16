/* networkd only: FSEventStreamStart & FSEventsGetCurrentEventId hang forever waiting on fseventsd, blocking all CFNetwork/apt/geod networking. */
#include <stdint.h>
extern unsigned char FSEventStreamStart(void *);
extern uint64_t FSEventsGetCurrentEventId(void);
static unsigned char my_fsestart(void *s) { (void)s; return 1; }
static uint64_t my_fsecur(void) { return 1ULL; }
struct interpose { void *rep, *orig; };
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab[] = {
    {(void *)my_fsestart, (void *)FSEventStreamStart},
    {(void *)my_fsecur, (void *)FSEventsGetCurrentEventId},
};
