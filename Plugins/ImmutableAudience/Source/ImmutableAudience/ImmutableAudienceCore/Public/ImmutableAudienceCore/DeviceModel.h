#pragma once

// The text for the game_launch property device_model. Unity sends SystemInfo.deviceModel, the model of the machine, so
// this builds the same text from what Unreal reports. Nothing here calls the engine: the caller reads the values and
// passes them in.
#include <string>

namespace imtbl::audience {

// Windows: "<product> (<manufacturer>)" from the BIOS strings, as Unity prints it. A maker's placeholder such as
// "System Product Name" or "To Be Filled By O.E.M." is sent as it is. A maker alone is not a model, so no product gives "".
std::string WindowsDeviceModel(const std::string& product, const std::string& manufacturer);

// Android: "<manufacturer> <model>", as Unity prints it ("samsung SM-S948U"). No model gives "".
std::string AndroidDeviceModel(const std::string& manufacturer, const std::string& model);

// The engine's own value is "<cpu vendor>|<cpu brand>", with "|<chipset>" added on some platforms: the CPU, which `cpu`
// already carries. Returns "" for that and the trimmed value for anything else.
std::string DeviceModelUnlessCpu(const std::string& engine_value, const std::string& cpu_vendor,
                                 const std::string& cpu_brand);

}  // namespace imtbl::audience
