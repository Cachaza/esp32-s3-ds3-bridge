// SPDX-License-Identifier: AGPL-3.0-or-later
// MinGW: gcc windows.c -o windows.exe -ldinput8 -ldxguid
#define DIRECTINPUT_VERSION 0x0800
#define COBJMACROS
#include <windows.h>
#include <dinput.h>
#include <stdio.h>
static IDirectInput8A *di;
static IDirectInputDevice8A *pad;
static BOOL CALLBACK find_pad(const DIDEVICEINSTANCEA *d, void *unused) {
    printf("DirectInput controller VID=%04x PID=%04x\n",LOWORD(d->guidProduct.Data1),HIWORD(d->guidProduct.Data1));
    if (d->guidProduct.Data1!=0x09cc054c) return DIENUM_CONTINUE;
    if (FAILED(IDirectInput8_CreateDevice(di,&d->guidInstance,&pad,NULL))) return DIENUM_CONTINUE;
    return DIENUM_STOP;
}
int main(void) {
    setbuf(stdout,NULL);
    if(FAILED(DirectInput8Create(GetModuleHandle(NULL),DIRECTINPUT_VERSION,&IID_IDirectInput8A,(void**)&di,NULL))) return 1;
    IDirectInput8_EnumDevices(di,DI8DEVCLASS_GAMECTRL,find_pad,NULL,DIEDFL_ATTACHEDONLY);
    if(!pad) { puts("No DS4-compatible gamepad"); return 2; }
    if(FAILED(IDirectInputDevice8_SetDataFormat(pad,&c_dfDIJoystick2)) ||
       FAILED(IDirectInputDevice8_SetCooperativeLevel(pad,GetDesktopWindow(),DISCL_BACKGROUND|DISCL_NONEXCLUSIVE)) ||
       FAILED(IDirectInputDevice8_Acquire(pad))) return 3;
    puts("Move the right stick both ways and press Cross within 180 seconds.");
    DIJOYSTATE2 state;
    int count=0,button=0;
    LONG leftMin=65535,leftMax=0;
    LONG lo=65535,hi=0;
    for(DWORD start=GetTickCount();GetTickCount()-start<180000;Sleep(8)) {
        IDirectInputDevice8_Poll(pad);
        if(FAILED(IDirectInputDevice8_GetDeviceState(pad,sizeof(state),&state))) break;
        if(!count++) printf("First input X=%ld Y=%ld Z=%ld Rz=%ld\n",state.lX,state.lY,state.lZ,state.lRz);
        if(state.lX<leftMin) leftMin=state.lX;
        if(state.lX>leftMax) leftMax=state.lX;
        if(state.lZ<lo) lo=state.lZ;
        if(state.lZ>hi) hi=state.lZ;
        button|=state.rgbButtons[1]!=0;
        if(!lo && hi==65535 && button) break;
    }
    printf("Left X=%ld..%ld\n",leftMin,leftMax);
    printf("Reads=%d right X=%ld..%ld Cross=%d\n",count,lo,hi,button);
    IDirectInputDevice8_Unacquire(pad);
    IDirectInputDevice8_Release(pad);
    IDirectInput8_Release(di);
    return count && !lo && hi==65535 && button ? 0 : 4;
}
