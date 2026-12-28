#!/bin/bash
# Exercise the real transport-neutral session with deterministic hardware stubs.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p .local
cat >.local/controller-session.c <<'C'
#include <stdio.h>
#include <assert.h>
#include <string.h>
#include "receiver.h"
#include "settings.h"
#include "motion.h"
#include "timing.h"
#include "trace.h"
#define ESP_ERROR_CHECK(x) ((void)0)
static int scenario,step,start,stop,detached,submitted,commit,restart;
static int gpio_get_level(int pin) { (void)pin; return 1; }
#define GPIO_NUM_0 0
#define pdMS_TO_TICKS(n) (n)
static void vTaskDelay(int ticks) { (void)ticks; }
static int64_t esp_timer_get_time(void) { return step*1000; }
static void esp_restart(void) { restart++; }
bool connect_pad(void) { return scenario!=0; }
bool read_pad(pad_t *p,bool *updated) {
    step++;
    if (step==5) return false;
    *updated=scenario==2 && step==2;
    if (*updated) { *p=NEUTRAL; p->buttons=1; }
    return true;
}
void stop_pad(void) { stop++; }
void settings_load(void) {}
void settings_commit(void) { commit++; }
uint32_t settings_version(void) { return step>=4; }
profile_t settings_current(void) {
    profile_t profile=DEFAULT_PROFILE;
    if (step>=4) profile.map[0]=1;
    return profile;
}
void settings_sample(bool live,uint8_t battery,bool calibrated,pad_t raw,pad_t out,int16_t yaw,uint32_t count) {
    assert(live && battery==0xff && !calibrated && !yaw && count==1);
    assert(raw.buttons==1 && out.buttons==(step==4?2:1));
}
void usb_start(void) { assert(step==2); start++; }
void usb_stop(void) { assert(stop); detached++; }
void usb_update(pad_t p,const motion_t *m,int64_t now,const uint32_t *early) {
    assert(start && !early && !m->yaw && now==esp_timer_get_time());
    assert(p.buttons==(step==5?0:step==4?2:1));
    submitted++;
}
C
sed -n '/^uint32_t trace/,$p' controllers/main/receiver.c >>.local/controller-session.c
cat >>.local/controller-session.c <<'C'
int main(void) {
    app_main();
    assert(!start && !restart && !submitted);
    scenario=1;
    app_main();
    assert(!start && !detached && !submitted && stop==1 && restart==1);
    step=0;
    scenario=2;
    app_main();
    assert(start==1 && detached==1 && stop==2 && submitted==4 && commit==2 && restart==2);
    puts("PASS no ghost device on failure or silent link, live profile change, held input and neutral detach");
}
C
cc -std=c11 -O1 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover \
    -Icontrollers/main -Imain -Ilink .local/controller-session.c -lm -o .local/controller-session
.local/controller-session
