#include "ImmutableAudienceCore/DeviceModel.h"

#include "Strings.h"

namespace imtbl::audience {

std::string WindowsDeviceModel(const std::string& product, const std::string& manufacturer) {
  const std::string name = Trim(product);
  const std::string maker = Trim(manufacturer);
  if (name.empty()) return std::string();
  return maker.empty() ? name : name + " (" + maker + ")";
}

std::string LinuxDeviceModel(const std::string& product, const std::string& vendor) {
  return WindowsDeviceModel(product, vendor);
}

std::string AndroidDeviceModel(const std::string& manufacturer, const std::string& model) {
  const std::string name = Trim(model);
  const std::string maker = Trim(manufacturer);
  if (name.empty()) return std::string();
  return maker.empty() ? name : maker + " " + name;
}

std::string DeviceModelUnlessCpu(const std::string& engine_value, const std::string& cpu_vendor,
                                 const std::string& cpu_brand) {
  const std::string value = Trim(engine_value);
  const std::string brand = Trim(cpu_brand);
  // With a chipset the engine writes "_" for a "|" inside the brand.
  std::string joined_brand = brand;
  for (char& c : joined_brand) {
    if (c == '|') c = '_';
  }
  for (const std::string& b : {brand, joined_brand}) {
    const std::string cpu = Trim(cpu_vendor) + "|" + b;
    if (value == cpu || value.compare(0, cpu.size() + 1, cpu + "|") == 0) return std::string();
  }
  return value;
}

}  // namespace imtbl::audience
