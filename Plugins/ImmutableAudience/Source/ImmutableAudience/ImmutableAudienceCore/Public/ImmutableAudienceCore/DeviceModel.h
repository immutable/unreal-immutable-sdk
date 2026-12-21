#pragma once

// The text for the game_launch property device_model: the model of the machine, built from what the engine reports.
// Nothing here calls the engine: the caller reads the values and passes them in.
#include <string>

namespace imtbl::audience {

// Windows: "<product> (<manufacturer>)" from the BIOS strings. A maker's placeholder such as
// "System Product Name" or "To Be Filled By O.E.M." is sent as it is. A maker alone is not a model, so no product gives "".
std::string WindowsDeviceModel(const std::string& product, const std::string& manufacturer);

// Linux: the same text from the DMI files product_name and sys_vendor, which hold the strings Windows reads from the BIOS.
std::string LinuxDeviceModel(const std::string& product, const std::string& vendor);

// Android: "<manufacturer> <model>" ("samsung SM-S948U"). No model gives "".
std::string AndroidDeviceModel(const std::string& manufacturer, const std::string& model);

// The engine's own value is "<cpu vendor>|<cpu brand>", with "|<chipset>" added on some platforms: the CPU, which `cpu`
// already carries. Returns "" for that and the trimmed value for anything else.
std::string DeviceModelUnlessCpu(const std::string& engine_value, const std::string& cpu_vendor,
                                 const std::string& cpu_brand);

}  // namespace imtbl::audience
