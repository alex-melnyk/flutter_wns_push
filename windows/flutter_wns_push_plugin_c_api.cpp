#include "include/flutter_wns_push/flutter_wns_push_plugin_c_api.h"

#include <flutter/plugin_registrar_windows.h>

#include "flutter_wns_push_plugin.h"

void FlutterWnsPushPluginCApiRegisterWithRegistrar(
    FlutterDesktopPluginRegistrarRef registrar) {
  flutter_wns_push::FlutterWnsPushPlugin::RegisterWithRegistrar(
      flutter::PluginRegistrarManager::GetInstance()
          ->GetRegistrar<flutter::PluginRegistrarWindows>(registrar));
}
