#include <squirrel.h>
SQInteger tn_scene_effect_method(HSQUIRRELVM vm);

// Compatibility code written from calls in the local scripts, not original source.
// Only immediate actions are supported until a frame scheduler drives timers.
SQRESULT tn_register_scene(HSQUIRRELVM vm) {
    sq_pushroottable(vm);sq_pushstring(vm,"_totonoSceneEffect",-1);sq_newclosure(vm,tn_scene_effect_method,0);sq_newslot(vm,-3,SQFalse);sq_pop(vm,1);
    const char source[] = R"SQ(
function _totonoFiniteNumber(value) {
    local kind = typeof value;
    if (kind != "integer" && kind != "float") throw "Expected a finite number";
    if (value != value || value > 3.402823466e38 || value < -3.402823466e38)
        throw "Expected a finite number";
    return value.tofloat();
}
class SQProcess {
    _name = null;
    _locked = false;
    _disused = false;
    constructor(name) {
        if (typeof name != "string" || name.len() == 0 || name.len() > 256)
            throw "SQProcess expects a nonempty name of at most 256 bytes";
        _name = name;
    }
    function setLock(value) {
        if (typeof value != "integer" || (value != 0 && value != 1)) throw "SQProcess.setLock expects 0 or 1";
        _locked = value != 0;
    }
    function setDisused(value) {
        if (typeof value != "integer" || (value != 0 && value != 1)) throw "SQProcess.setDisused expects 0 or 1";
        _disused = value != 0;
    }
}
class SQScene {
    _enabled = true;
    _timeScale = 1.0;
    _effectTimeScale = 1.0;
    _lightTimeScale = 1.0;
    _timers = null;
    constructor(name) {
        if (name != "Scene") throw "SQScene expects the observed Scene name";
        _timers = {};
    }
    function setRadialBlur(x, y, power, time = 0, tempo = 0) {
        _totonoSceneEffect("set", x, y, power, time, tempo);
    }
    function getRadialBlurPowerTimer() { return _totonoSceneEffect("get"); }
    function setRadialBlurPowerTimer(value) { _totonoSceneEffect("timer", value); }
    function setEnable(value) {
        if (typeof value != "integer" || (value != 0 && value != 1)) throw "SQScene.setEnable expects 0 or 1";
        _enabled = value != 0;
        _totonoSceneEffect("enable", value);
    }
    function setTimeScale(value) {
        value = _totonoFiniteNumber(value);
        if (value < 0) throw "Negative scene time scale is unsupported";
        _timeScale = value;
    }
    function setEffectTimeScale(value) {
        value = _totonoFiniteNumber(value);
        if (value < 0) throw "Negative effect time scale is unsupported";
        _effectTimeScale = value;
        _totonoSceneEffect("scale", value);
    }
    function setLightTimeScale(value) {
        value = _totonoFiniteNumber(value);
        if (value < 0) throw "Negative light time scale is unsupported";
        _lightTimeScale = value;
    }
}
function _sceneTimerGetter(key) {
    return function() : (key) { return _timers.rawin(key) ? _timers[key] : 0.0; };
}
function _sceneTimerSetter(key) {
    return function(value) : (key) { _timers[key] <- _totonoFiniteNumber(value); };
}
foreach (name in ["RotateLight", "MoveLightLookAt", "LightColor", "FogNear", "FogFar", "FogColor",
                "SoftFocusBlurPower", "SoftFocusBlendPower", "ToneMappingBias",
                "ToneMappingDarkClamp", "ToneMappingLightClamp", "DOFMiddle", "DOFFar",
                "HDRBrightPassLowLimit", "HDRBrightPower", "HDRBloom"]) {
    SQScene["get" + name + "Timer"] <- _sceneTimerGetter(name);
    SQScene["set" + name + "Timer"] <- _sceneTimerSetter(name);
}
class Vector3D {
    x = 0.0;
    y = 0.0;
    z = 0.0;
    constructor() {}
}
class SQAction1D {
    _name = null;
    _now = 0.0;
    _initialized = false;
    _timeScale = 1.0;
    _power = 1.0;
    constructor(name) {
        if (typeof name != "string" || name.len() == 0 || name.len() > 256)
            throw "SQAction1D expects a nonempty name of at most 256 bytes";
        _name = name;
    }
    function setAction(src, dst, time, tempo) {
        src = _totonoFiniteNumber(src);
        dst = _totonoFiniteNumber(dst);
        if (typeof time != "integer" || time != 0)
            throw "Unsupported SQAction1D duration: frame scheduling is not implemented";
        if (typeof tempo != "integer" || tempo != 0)
            throw "Unsupported SQAction1D tempo";
        _now = dst;
        _initialized = true;
    }
    function getNow() {
        if (!_initialized) throw "SQAction1D has no action";
        return _now * _power;
    }
    function getNowNoPower() {
        if (!_initialized) throw "SQAction1D has no action";
        return _now;
    }
    function setPower(value) { _power = _totonoFiniteNumber(value); }
    function getPower() { return _power; }
    function isActive() { return false; }
    function getTimer() { return 0; }
    function getActionTime() { return 0; }
    function setTimer(value) {
        if (typeof value != "integer" || value != 0) throw "Immediate SQAction1D timer must be zero";
    }
    function setTimeScale(value) {
        value = _totonoFiniteNumber(value);
        if (value < 0) throw "Negative action time scale is unsupported";
        _timeScale = value;
    }
}
)SQ";
    SQRESULT result = sq_compilebuffer(vm, source, sizeof(source) - 1, "Totono/Scene", SQTrue);
    if (SQ_SUCCEEDED(result)) { sq_pushroottable(vm); result = sq_call(vm, 1, SQFalse, SQTrue); }
    if (SQ_SUCCEEDED(result)) sq_pop(vm, 1);
    return result;
}
