#import <GameController/GameController.h>
#include <squirrel.h>

// Mware button flags follow XInput: d-pad 0x1...0x8, Start 0x10, Back 0x20, stick clicks 0x40/0x80,
// shoulders 0x100/0x200, A/B/X/Y 0x1000...0x8000, and the triggers as 0x10000/0x20000.
namespace {
const int padLimit = 4;
unsigned padHeld[padLimit];      // buttons down on the latest frame
unsigned padPrevious[padLimit];  // buttons down on the frame before
unsigned sample(GCController *controller) {
    GCExtendedGamepad *pad = controller.extendedGamepad;
    if (!pad) return 0;
    unsigned flags = 0;
    if (pad.dpad.up.pressed) flags |= 0x1; if (pad.dpad.down.pressed) flags |= 0x2;
    if (pad.dpad.left.pressed) flags |= 0x4; if (pad.dpad.right.pressed) flags |= 0x8;
    if (pad.buttonMenu.pressed) flags |= 0x10; if (pad.buttonOptions.pressed) flags |= 0x20;
    if (pad.leftThumbstickButton.pressed) flags |= 0x40; if (pad.rightThumbstickButton.pressed) flags |= 0x80;
    if (pad.leftShoulder.pressed) flags |= 0x100; if (pad.rightShoulder.pressed) flags |= 0x200;
    if (pad.buttonA.pressed) flags |= 0x1000; if (pad.buttonB.pressed) flags |= 0x2000;
    if (pad.buttonX.pressed) flags |= 0x4000; if (pad.buttonY.pressed) flags |= 0x8000;
    if (pad.leftTrigger.pressed) flags |= 0x10000; if (pad.rightTrigger.pressed) flags |= 0x20000;
    return flags;
}
// GAMEPAD_INPUT_STATE: 0 free, 1 pressed this frame, 2 held, 3 released this frame.
int padState(SQInteger index, SQInteger button) {
    if (index >= padLimit) return 0;
    bool now = padHeld[index] & button, before = padPrevious[index] & button;
    return now ? (before ? 2 : 1) : (before ? 3 : 0);
}
}
// Called once per frame so press and release edges last exactly one script step.
void tn_gamepad_update() {
    NSArray<GCController *> *controllers = [GCController controllers];
    for (int i = 0; i < padLimit; ++i) {
        padPrevious[i] = padHeld[i];
        padHeld[i] = i < (int)controllers.count ? sample(controllers[i]) : 0;
    }
}
SQInteger tn_gamepad_state(HSQUIRRELVM vm) {
    SQInteger index, button;
    if(sq_gettop(vm)!=3 || sq_gettype(vm,2)!=OT_INTEGER || sq_gettype(vm,3)!=OT_INTEGER ||
       SQ_FAILED(sq_getinteger(vm,2,&index)) || SQ_FAILED(sq_getinteger(vm,3,&button)) ||
       index<0 || index>15 || button<=0 || (button & ~SQInteger(0x3f3ff)))
        return sq_throwerror(vm,"Invalid gamepad index or button");
    sq_pushinteger(vm,padState(index,button)); return 1;
}

SQInteger tn_button_state(HSQUIRRELVM vm) {
    SQInteger index, button, flag;
    // CApp.isButtonDown applies tointeger before delegating, so this receives integers.
    if(sq_gettop(vm)!=4 || sq_gettype(vm,2)!=OT_INTEGER || sq_gettype(vm,3)!=OT_INTEGER || sq_gettype(vm,4)!=OT_INTEGER ||
       SQ_FAILED(sq_getinteger(vm,2,&index)) || SQ_FAILED(sq_getinteger(vm,3,&button)) || SQ_FAILED(sq_getinteger(vm,4,&flag)) ||
       index<0 || index>15 || button<=0 || (button & ~SQInteger(0x3f3ff)) || (flag!=0 && flag!=1))
        return sq_throwerror(vm,"Invalid button index, button or flag");
    // ponytail: the flag is read as "a held button also counts"; the scripts only pass it for repeat navigation.
    // Must be a real bool: integer 0 is truthy in Squirrel.
    auto state=padState(index,button);
    sq_pushbool(vm,(state==1||(flag==1&&state==2))?SQTrue:SQFalse); return 1;
}
