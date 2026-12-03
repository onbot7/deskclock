/* Host tests for main/feeds/pomodoro.c */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "pomodoro.h"

static void test_parse(void)
{
    pomo_cmd_t c;
    assert(pomo_parse("{\"action\":\"start\",\"work_min\":50,\"break_min\":10,\"long_min\":20,"
                      "\"rounds\":2,\"label\":\"Study\"}", &c));
    assert(c.action == POMO_START && c.work_s == 3000 && c.break_s == 600 && c.long_s == 1200);
    assert(c.rounds == 2 && !strcmp(c.label, "Study"));
    assert(pomo_parse("{\"action\":\"start\"}", &c));                  /* defaults */
    assert(c.work_s == 1500 && c.break_s == 300 && c.long_s == 900 && c.rounds == 4 && !c.label[0]);
    assert(pomo_parse("{\"action\":\"pause\"}", &c) && c.action == POMO_PAUSE);
    assert(pomo_parse("{\"action\":\"stop\"}", &c) && c.action == POMO_STOP);
    assert(!pomo_parse("{\"action\":\"start\",\"work_min\":0}", &c));
    assert(!pomo_parse("{\"action\":\"start\",\"work_min\":181}", &c));
    assert(!pomo_parse("{\"action\":\"start\",\"rounds\":13}", &c));
    assert(!pomo_parse("{\"action\":\"dance\"}", &c));
    assert(!pomo_parse("nope", &c));
}

static pomo_t start(int work, int brk, int lng, int rounds)
{
    pomo_t p;
    pomo_cmd_t c = { .action = POMO_START, .work_s = work, .break_s = brk, .long_s = lng, .rounds = rounds };
    pomo_apply(&p, &c, 1000);
    return p;
}

static void test_cycle(void)
{
    pomo_t p = start(60, 10, 30, 2);
    assert(p.phase == POMO_WORK && p.round == 1 && pomo_remaining(&p, 1000) == 60);
    assert(pomo_tick(&p, 1059) == POMO_EV_NONE && pomo_remaining(&p, 1059) == 1);
    assert(pomo_progress_pct(&p, 1030) == 50);
    assert(pomo_tick(&p, 1060) == POMO_EV_PHASE && p.phase == POMO_BREAK && p.round == 1);
    assert(pomo_remaining(&p, 1060) == 10);
    assert(pomo_tick(&p, 1070) == POMO_EV_PHASE && p.phase == POMO_WORK && p.round == 2);
    /* the last work round is followed by the long break, then done */
    assert(pomo_tick(&p, 1130) == POMO_EV_PHASE && p.phase == POMO_LONG);
    assert(pomo_tick(&p, 1160) == POMO_EV_DONE && p.phase == POMO_IDLE);
    assert(!pomo_active(&p));
}

static void test_late_tick_catches_up(void)
{
    pomo_t p = start(60, 10, 30, 4);
    /* clock busy for 75 s: one tick lands after both work and break ended */
    assert(pomo_tick(&p, 1075) == POMO_EV_PHASE);
    assert(p.phase == POMO_WORK && p.round == 2 && pomo_remaining(&p, 1075) == 55);
}

static void test_pause_resume_skip_stop(void)
{
    pomo_t p = start(60, 10, 30, 4);
    pomo_cmd_t c = { .action = POMO_PAUSE };
    pomo_apply(&p, &c, 1020);
    assert(p.paused && pomo_remaining(&p, 5000) == 40);          /* frozen while paused */
    assert(pomo_tick(&p, 5000) == POMO_EV_NONE);
    c.action = POMO_RESUME;
    pomo_apply(&p, &c, 5000);
    assert(!p.paused && pomo_remaining(&p, 5010) == 30);
    c.action = POMO_SKIP;
    pomo_apply(&p, &c, 5010);
    assert(p.phase == POMO_BREAK && pomo_remaining(&p, 5010) == 10);
    c.action = POMO_STOP;
    pomo_apply(&p, &c, 5011);
    assert(p.phase == POMO_IDLE && !pomo_active(&p));
    c.action = POMO_RESUME;                                      /* nothing to resume */
    pomo_apply(&p, &c, 5012);
    assert(!pomo_active(&p));
}

static void test_json(void)
{
    pomo_t p = start(60, 10, 30, 4);
    strcpy(p.label, "Study");
    cJSON *j = pomo_to_json(&p, 1030);
    char *s = cJSON_PrintUnformatted(j);
    assert(strstr(s, "\"phase\":\"work\"") && strstr(s, "\"remaining_s\":30") &&
           strstr(s, "\"round\":1") && strstr(s, "\"rounds\":4") && strstr(s, "\"paused\":false") &&
           strstr(s, "\"label\":\"Study\""));
    cJSON_free(s);
    cJSON_Delete(j);
}

int main(void)
{
    test_parse();
    test_cycle();
    test_late_tick_catches_up();
    test_pause_resume_skip_stop();
    test_json();
    puts("test_pomodoro: OK");
    return 0;
}
