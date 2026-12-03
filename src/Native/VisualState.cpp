#include "VisualState.h"

SQInteger tn_visual_serialize(HSQUIRRELVM vm){
    try {
        // File callbacks are followed by the complete native payload in GraphSnapshot.cpp.
        if(sq_gettop(vm)==2&&sq_gettype(vm,2)==OT_STRING){if(!tn_visual_file_callbacks(vm))throw std::runtime_error("Visual file state requires SerializeRootTable or DeserializeRootTable");sq_pushbool(vm,SQTrue);return 1;}
        if(sq_gettop(vm)!=1)throw std::runtime_error("Visual serialize expects no arguments");
        TNVisualState a;uint8_t kind=0;a.field(kind);
        if(tn_sprite_visual_state(vm,1,a))kind=1;else if(tn_text_visual_state(vm,1,a))kind=2;else if(tn_camera_visual_state(vm,1,a))kind=3;else throw std::runtime_error("Invalid visual instance");
        a.bytes[0]=kind;sq_newtable(vm);sq_pushstring(vm,"visual",-1);sq_pushstring(vm,reinterpret_cast<const char *>(a.bytes.data()),SQInteger(a.bytes.size()));sq_newslot(vm,-3,SQFalse);return 1;
    }catch(const std::exception &e){return sq_throwerror(vm,e.what());}
}
SQInteger tn_visual_deserialize(HSQUIRRELVM vm){
    try {
        if(sq_gettop(vm)==2&&sq_gettype(vm,2)==OT_STRING){if(!tn_visual_file_callbacks(vm))throw std::runtime_error("Visual file state requires SerializeRootTable or DeserializeRootTable");sq_pushbool(vm,SQTrue);return 1;}
        if(sq_gettop(vm)!=2||sq_gettype(vm,2)!=OT_TABLE)throw std::runtime_error("Visual deserialize expects one table");
        sq_pushstring(vm,"visual",-1);
        // Old TNF2 callbacks saved empty tables. Their wrappers still restore the original fields.
        if(SQ_FAILED(sq_get(vm,2)))return 0;
        const char *raw=nullptr;auto size=sq_getsize(vm,-1);if(SQ_FAILED(sq_getstring(vm,-1,&raw))||size<1||size>64*1024*1024)throw std::runtime_error("Invalid serialized visual state");
        TNVisualState a(std::vector<uint8_t>(raw,raw+size));sq_pop(vm,1);uint8_t kind=0;a.field(kind);
        bool matched=kind==1?tn_sprite_visual_state(vm,1,a):kind==2?tn_text_visual_state(vm,1,a):kind==3?tn_camera_visual_state(vm,1,a):false;
        if(!matched)throw std::runtime_error("Serialized visual type mismatch");a.finish();return 0;
    }catch(const std::exception &e){return sq_throwerror(vm,e.what());}
}
