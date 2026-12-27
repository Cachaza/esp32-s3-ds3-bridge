#include <SDL3/SDL.h>
#include <stdio.h>
int main(void) {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,"1");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) return 1;
    SDL_Gamepad *pad=NULL;
    int max=0, min=32767;
    for (Uint64 start=SDL_GetTicks(); SDL_GetTicks()-start<13000; SDL_Delay(8)) {
        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if (e.type==SDL_EVENT_JOYSTICK_ADDED) {
                SDL_JoystickID id=e.jdevice.which;
                if (SDL_GetJoystickVendorForID(id)!=0x54c || SDL_GetJoystickProductForID(id)!=0x9cc) continue;
                printf("Joystick %s mapped=%d\n", SDL_GetJoystickNameForID(id), SDL_IsGamepad(id));
                if (!pad && SDL_IsGamepad(id)) {
                    pad=SDL_OpenGamepad(id);
                    if (pad) printf("Gamepad %s\n",SDL_GetGamepadName(pad));
                }
            }
        }
        if (!pad) continue;
        if(!SDL_GamepadConnected(pad)) break;
        int x=SDL_GetGamepadAxis(pad,SDL_GAMEPAD_AXIS_RIGHTX);
        if (x>max) max=x;
        if (x<min) min=x;
    }
    printf("SDL3 right X min=%d max=%d\n",min,max);
    if(pad) SDL_CloseGamepad(pad);
    SDL_Quit();
    return max>min ? 0 : 1;
}
