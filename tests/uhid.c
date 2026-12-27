// SPDX-License-Identifier: AGPL-3.0-or-later
// Run inside a disposable Linux guest with hid-playstation, evdev and uhid.
// Input directory from tools/capture.py. No USB or RF access in the guest.
#include <linux/uhid.h>
#include <linux/input.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <dirent.h>

static int fd;
static void check(int ok,const char *op) { if(!ok){perror(op);exit(1);} }
static int load(const char *file,void *buf,int size) {
    int f=open(file,O_RDONLY);
    check(f>=0,file);
    int n=read(f,buf,size);
    check(n>0,file);
    close(f);
    return n;
}
static void send_event(struct uhid_event *e) {
    check(write(fd,e,sizeof(*e))==sizeof(*e),"UHID write");
}
static int gamepad(void) {
    DIR *d=opendir("/dev/input");
    if(!d) return -1;
    struct dirent *entry;
    int pad=-1;
    while ((entry=readdir(d))) {
        if(strncmp(entry->d_name,"event",5)) continue;
        int f=openat(dirfd(d),entry->d_name,O_RDWR|O_NONBLOCK);
        if(f<0) continue;
        struct input_absinfo a;
        char name[256]={0};
        if(ioctl(f,EVIOCGNAME(sizeof(name)),name)>0 && strstr(name,"S3 DualShock")
            && ioctl(f,EVIOCGABS(ABS_RX),&a)==0 && a.maximum==255) {
            pad=f;
            printf("evdev %s %s\n",entry->d_name,name);
            break;
        }
        close(f);
    }
    closedir(d);
    return pad;
}
int main(void) {
    setbuf(stdout,NULL);
    fd=open("/dev/uhid",O_RDWR|O_NONBLOCK);
    check(fd>=0,"uhid");
    struct uhid_event e={.type=UHID_CREATE2};
    struct uhid_create2_req *c=&e.u.create2;
    strcpy((char*)c->name,"S3 DualShock 3 Bridge");
    c->bus=BUS_USB; c->vendor=0x054c; c->product=0x09cc; c->version=0x100;
    c->rd_size=load("descriptor",c->rd_data,sizeof(c->rd_data));
    send_event(&e);
    int pad=-1, step=0, expected=-1, features=0;
    // Allow the kernel's 5 s UHID feature timeout plus a second for evdev.
    for(int tick=0;tick<600;tick++) {
        struct pollfd p={fd,POLLIN,0};
        if(poll(&p,1,10)>0) {
            check(read(fd,&e,sizeof(e))>0,"read event");
            if(e.type==UHID_GET_REPORT) {
                unsigned id=e.u.get_report.rnum;
                char file[32];
                snprintf(file,sizeof(file),"feature%u",id);
                struct uhid_event resp={.type=UHID_GET_REPORT_REPLY};
                struct uhid_get_report_reply_req *r=&resp.u.get_report_reply;
                r->id=e.u.get_report.id;
                r->size=load(file,r->data,sizeof(r->data));
                printf("probe %u bytes=%u\n",id,r->size);
                features|=id==2 ? 1 : id==18 ? 2 : id==163 ? 4 : 0;
                send_event(&resp);
            } else if(e.type==UHID_OUTPUT) {
                unsigned char *b=e.u.output.data;
                if(e.u.output.size>=6 && b[0]==5 && (b[1]&1) && b[4] && b[5] && step==3) {
                    printf("PASS Linux evdev FF_RUMBLE to HID 05 weak=%u strong=%u\n",b[4],b[5]);
                    return 0;
                }
            }
        }
        if(pad<0 && features==7) pad=gamepad();
        if(pad<0) continue;
        if(expected>=0) {
            struct input_absinfo a;
            check(!ioctl(pad,EVIOCGABS(ABS_RX),&a),"ABS_RX");
            if(a.value!=expected) continue;
            printf("ABS_RX=%d\n",a.value);
            expected=-1;
        }
        if(step<2) {
            struct uhid_event in={.type=UHID_INPUT2};
            in.u.input2.size=load(step?"input1":"input0",in.u.input2.data,sizeof(in.u.input2.data));
            check(in.u.input2.size==64,"input size");
            expected=in.u.input2.data[3];
            send_event(&in);
            step++;
        } else if(step==2) {
            puts("PASS Linux EV_ABS input");
            struct ff_effect effect={.type=FF_RUMBLE,.id=-1,.replay.length=350};
            effect.u.rumble.weak_magnitude=0x4000;
            effect.u.rumble.strong_magnitude=0x8000;
            check(!ioctl(pad,EVIOCSFF,&effect),"EVIOCSFF");
            struct input_event start={.type=EV_FF,.code=effect.id,.value=1};
            check(write(pad,&start,sizeof(start))==sizeof(start),"EV_FF");
            step++;
        }
    }
    fprintf(stderr,"Timeout at step %d, features=%d\n",step,features);
    return 1;
}
