/* SPDX-License-Identifier: AGPL-3.0-or-later */
#pragma once
// ACL queue and L2CAP helpers adapted from yu1745/esp32s3-classic-bt.
#include "bt_br/bt_host.h"
#include <string.h>


static unsigned le(const uint8_t *p) { return p[0] | p[1]<<8; }
static void put(uint8_t *p, unsigned v) { p[0] = v; p[1] = v>>8; }

bool bt_host_queue(struct bt_host *h, uint8_t llid, const uint8_t *p, size_t n)
{
	unsigned mtu = llid == 3 ? 17 : BT_HOST_MTU;
	if (!n || n > (BT_HOST_QUEUE-h->count)*mtu) return false;
	while (n) {
		struct bt_acl *a = &h->queue[(h->head+h->count++) % BT_HOST_QUEUE];
		a->llid = llid;
		a->len = n > mtu ? mtu : n;
		memcpy(a->data, p, a->len);
		p += a->len;
		n -= a->len;
		llid = 1;
	}
	return true;
}

void bt_host_ack(struct bt_host *h)
{
	if (h->count) { h->head = (h->head+1)%BT_HOST_QUEUE; h->count--; }
}

static bool send_sdu(struct bt_host *h, unsigned cid, const uint8_t *payload, size_t n)
{
	uint8_t buf[1024];
	if (n > sizeof(buf)-4) return false;
	put(buf, n);
	put(buf+2, cid);
	memcpy(buf+4, payload, n);
	return bt_host_queue(h, 2, buf, n+4);
}

static void signal_reply(struct bt_host *h, unsigned op, unsigned id, const uint8_t *p, size_t n)
{
	uint8_t cmd[680];
	if (n > sizeof(cmd)-4) return;
	cmd[0] = op; cmd[1] = id;
	put(cmd+2, n);
	memcpy(cmd+4, p, n);
	send_sdu(h, 1, cmd, n+4);
}
