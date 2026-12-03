/* Host tests for main/feeds/ipe.c (Atkinson & Wald 2007 intensity prediction) */
#include <assert.h>
#include <stdio.h>
#include "ipe.h"

int main(void)
{
    /* computed from the published California coefficients (h 14 km, Rt 30 km) */
    assert(ipe_mmi(6.0f, 0.0) == 7);       /* 6.80 */
    assert(ipe_mmi(5.0f, 50.0) == 3);      /* 3.38 */
    assert(ipe_mmi(7.0f, 100.0) == 5);     /* 4.93 */
    assert(ipe_mmi(6.5f, 20.0) == 6);      /* 6.41 */
    assert(ipe_mmi(4.5f, 300.0) == 1);     /* 1.24 */
    assert(ipe_mmi(7.5f, 9000.0) == 1);    /* -7.82: floored */
    assert(ipe_mmi(9.0f, 0.0) == 12);      /* 12.8: clamped */
    puts("test_ipe: OK");
    return 0;
}
