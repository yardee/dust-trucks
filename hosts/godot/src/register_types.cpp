#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>

#include "dt_clods.h"
#include "dt_dirt.h"
#include "dt_host.h"
#include "dt_roadside.h"
#include "dt_rubble.h"
#include "dt_sound.h"
#include "dt_spray.h"
#include "dt_terrain.h"

using namespace godot;

namespace {

void initialize(ModuleInitializationLevel level) {
  if (level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
  GDREGISTER_CLASS(DtSoundPlayback);
  GDREGISTER_CLASS(DtSound);
  GDREGISTER_CLASS(DtHost);
  GDREGISTER_CLASS(DtTerrain);
  GDREGISTER_CLASS(DtClods);
  GDREGISTER_CLASS(DtDirt);
  GDREGISTER_CLASS(DtSpray);
  GDREGISTER_CLASS(DtRoadside);
  GDREGISTER_CLASS(DtRubble);
}

void terminate(ModuleInitializationLevel) {}

}  // namespace

extern "C" GDExtensionBool GDE_EXPORT dust_trucks_init(GDExtensionInterfaceGetProcAddress get_proc_address,
                                                       GDExtensionClassLibraryPtr library,
                                                       GDExtensionInitialization *initialization) {
  GDExtensionBinding::InitObject init(get_proc_address, library, initialization);
  init.register_initializer(initialize);
  init.register_terminator(terminate);
  init.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
  return init.init();
}
