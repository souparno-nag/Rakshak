/* QNX-only definitions from brief section 8.3 plus small helpers. Not included by portable code or host tests. */
#pragma once
#ifndef __QNX__
#error "rk_qnx.h is QNX only"
#endif
#include <devctl.h>
#include <errno.h>
#include <stdint.h>
#include <sys/neutrino.h>
#include <sys/siginfo.h>
#include <time.h>
#include "rk_msgs.h"

#define RK_DCMD_HELLO  __DIOT(_DCMD_MISC, 0x51, uint32_t)    /* channel id: 0 = A, 1 = B */
#define RK_DCMD_VOTE   __DIOT(_DCMD_MISC, 0x52, rk_vote_t)
#define RK_PULSE_FRAME (_PULSE_CODE_MINAVAIL + 1)            /* value = (int)k (low 32 bits) */
#define RK_PULSE_TICK  (_PULSE_CODE_MINAVAIL + 2)            /* periodic timers */

/* Periodic CLOCK_MONOTONIC timer that sends pulse `code` to our own channel `chid`. Returns 0 or an errno value. */
static inline int rk_pulse_timer(int chid, int code, int64_t period_ns, timer_t *id)
{
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) {
        return errno;
    }
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, code, 0);
    if (timer_create(CLOCK_MONOTONIC, &ev, id) == -1) {
        return errno;
    }
    struct itimerspec its;
    its.it_value.tv_sec = period_ns / 1000000000LL;
    its.it_value.tv_nsec = period_ns % 1000000000LL;
    its.it_interval = its.it_value;
    if (timer_settime(*id, 0, &its, NULL) == -1) {
        return errno;
    }
    return 0;
}
