set -eu
d=.local
b=components/classic_spp
cat > "$d/dispatch.c" <<'EOF'
#include <stdio.h>
#include <stdint.h>
#include <assert.h>
#include "bt_br/bt_host.h"
#include "trace.h"
uint32_t trace[TRACE_COUNT];
struct work {
    struct bt_host *h;
    bool master,detach,open;
    size_t size;
    unsigned llid;
    const uint8_t *data;
};
EOF
sed -n '/^static bool early_input(/,/^}/p' "$b/src/spp_link.c" >> "$d/dispatch.c"
cat >> "$d/dispatch.c" <<'EOF'
int main(void) {
    uint8_t p[27]={50,0,65,0,0xa1,1};
    struct bt_host h={.open=true,.led_sent=true,.led_confirmed=true};
    struct work w={.h=&h,.open=true,.size=27,.data=p,.llid=2};
    assert(!early_input(&w));
    SET(LED_READY,1);
    SET(COMPLETE_ONLY,1); assert(!early_input(&w));
    SET(COMPLETE_ONLY,0); assert(early_input(&w));
    for(unsigned i=0;i<7;i++){
        uint8_t old=p[i];
        p[i]=0xff;
        assert(!early_input(&w));
        p[i]=old;
    }
    w.llid=3;assert(!early_input(&w));
    w.llid=1;assert(!early_input(&w));
    h.used=27;assert(!early_input(&w));
    memcpy(h.rx,p,27); assert(early_input(&w));
    w.detach=true; assert(!early_input(&w));
    w.detach=false; w.master=true; assert(!early_input(&w));
    w.master=false; w.size=0; assert(!early_input(&w));
    w.size=27; h.led_confirmed=false; assert(!early_input(&w));
    puts("PASS only live input fragments qualify for dispatch before TX");
}
EOF
cc -std=c11 -O1 -Wall -Werror -include string.h -fsanitize=address,undefined -fno-sanitize-recover -Ilink -I"$b/bt_br/include" "$d/dispatch.c" -o "$d/dispatch"
"$d/dispatch"
