#include "register_types.h"
#include "discord_rpc.h"
#include "radmin_network.h"
#include "enet_transport.h"
#include "world_sim.h"

#include <gdextension_interface.h>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>

using namespace godot;

void initialize_pixelwar_module(ModuleInitializationLevel p_level) {
    if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
        return;
    }
    GDREGISTER_CLASS(DiscordRpcClient);
    GDREGISTER_CLASS(RadminNetworkManager);
    GDREGISTER_CLASS(PixelWarNet);
    GDREGISTER_CLASS(PixelWarSim);
}

void uninitialize_pixelwar_module(ModuleInitializationLevel p_level) {
    if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
        return;
    }
}

extern "C" {
GDExtensionBool GDE_EXPORT pixelwar_library_init(
    GDExtensionInterfaceGetProcAddress p_get_proc_address,
    const GDExtensionClassLibraryPtr p_library,
    GDExtensionInitialization *r_initialization
) {
    godot::GDExtensionBinding::InitObject init_obj(p_get_proc_address, p_library, r_initialization);
    init_obj.register_initializer(initialize_pixelwar_module);
    init_obj.register_terminator(uninitialize_pixelwar_module);
    init_obj.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
    return init_obj.init();
}
}
