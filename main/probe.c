// SPDX-License-Identifier: AGPL-3.0-or-later
#include "esp_system.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include "radio.h"
#include "bt_br/bt_bb.h"
#include "bt_br/bt_rx.h"
#include "esp_sdr/esp_sdr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Exercise the same fast-lock sweep as the ELRS firmware, now on the BR grid.
// Only our own synthetic page ID goes to the correlator. No radio_send().
void probe(void) {
    uint8_t bits[68];
    const unsigned lap = 0x123456;
    bt_id_packet(lap, bits);
    int rc = radio_init(0);
    // A diagnostic runs only in maintenance mode. Do not retain its
    // 16-byte aligned, zero-padded correlator input during gameplay.
    const uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    uint32_t *iq=NULL;
    if (!rc) {
        iq=heap_caps_aligned_calloc(16,RADIO_SCAN_SAMPLES,sizeof(*iq),caps);
        if (!iq) {
            printf("PROBE needs %u aligned bytes, largest free block %u. Restart in maintenance mode and retry.\n",
                   (unsigned)(RADIO_SCAN_SAMPLES*sizeof(*iq)),(unsigned)heap_caps_get_largest_free_block(caps));
            rc=ESP_ERR_NO_MEM;
        }
    }
    unsigned captures=0, varied=0, matched=0, worst=0, sum=0, stage=0, scan=0;
    for (unsigned k=0; !rc && k<79; ++k) {
        // Even frequencies followed by odd, visiting each exactly once.
        unsigned mhz = 2402 + (2*k)%79;
        uint64_t t = radio_now();
        rc = radio_tune(mhz);
        unsigned dt = radio_now()-t;
        if (rc) break;
        sum += dt;
        if (dt>worst) worst=dt;
        const uint32_t *words;
        uint64_t start;
        rc = radio_capture(RADIO_SCAN_SAMPLES, 0, &words, &start, NULL, NULL);
        if (rc) break;
        ++captures;
        for (int j=1; j<RADIO_SCAN_SAMPLES; j++)
            if (words[j]!=words[0]) { ++varied; break; }
        t=radio_now();
        rc=radio_stage(bits,sizeof(bits),mhz);
        dt=radio_now()-t;
        if (dt>stage) stage=dt;
        if (rc) break;
        size_t cap;
        const uint32_t *dac=esp_sdr_tx_loop_buf(0,&cap);
        // Resample the staged 40 MS/s DAC words in memory at 16 MS/s.
        // ADC packs I above Q, DAC packs I below Q.
        for (int j=0;j<68*16;j++) {
            uint32_t v=dac[j*5/2];
            iq[128+j]=((v&1023)<<10)|((v>>10)&1023);
        }
        struct bt_rx_detect d;
        t=radio_now();
        bt_rx_scan_fast(iq,RADIO_SCAN_SAMPLES,lap,&d);
        dt=radio_now()-t;
        if (dt>scan) scan=dt;
        matched+=d.found && !d.errors;
    }
    heap_caps_free(iq);
    printf("PROBE rc=%d captures=%u varied=%u synthetic_ids=%u tune_sum_cycles=%u tune_max_cycles=%u stage_max_cycles=%u detect_max_cycles=%u\n",
           rc,captures,varied,matched,sum,worst,stage,scan);
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
}
