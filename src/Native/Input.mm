#import <GameController/GameController.h>
#include <squirrel.h>

SQInteger tn_gamepad_state(HSQUIRRELVM vm) {
    SQInteger index, button;
    // Mware uses button flags, including A = 0x1000 and triggers above 16 bits.
    if(sq_gettop(vm)!=3 || sq_gettype(vm,2)!=OT_INTEGER || sq_gettype(vm,3)!=OT_INTEGER ||
       SQ_FAILED(sq_getinteger(vm,2,&index)) || SQ_FAILED(sq_getinteger(vm,3,&button)) ||
       index<0 || index>15 || button<=0 || (button & ~SQInteger(0x3f3ff)))
        return sq_throwerror(vm,"Invalid gamepad index or button");
    if(index < [GCController controllers].count)
        return sq_throwerror(vm,"Connected gamepad mapping is not implemented; use keyboard or mouse");
    sq_pushinteger(vm,0); return 1;
}

SQInteger tn_button_state(HSQUIRRELVM vm) {
    SQInteger index, button, flag;
    // CApp.isButtonDown applies tointeger before delegating, so this receives integers.
    if(sq_gettop(vm)!=4 || sq_gettype(vm,2)!=OT_INTEGER || sq_gettype(vm,3)!=OT_INTEGER || sq_gettype(vm,4)!=OT_INTEGER ||
       SQ_FAILED(sq_getinteger(vm,2,&index)) || SQ_FAILED(sq_getinteger(vm,3,&button)) || SQ_FAILED(sq_getinteger(vm,4,&flag)) ||
       index<0 || index>15 || button<=0 || (button & ~SQInteger(0x3f3ff)) || (flag!=0 && flag!=1))
        return sq_throwerror(vm,"Invalid button index, button or flag");
    // ponytail: no button hardware is mapped on this host; the gamepad path already reports disconnected pads as released.
    // Must be a real bool: integer 0 is truthy in Squirrel.
    sq_pushbool(vm,SQFalse); return 1;
}
