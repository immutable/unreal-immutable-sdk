// The device_model text per platform. The Windows and Android strings are values Unity sent that were read in the dev
// data; the CPU strings are what the engine returned on a Windows and a Mac machine.
#include "ImmutableAudienceCore/DeviceModel.h"
#include "check.h"

namespace {
using imtbl::audience::AndroidDeviceModel;
using imtbl::audience::DeviceModelUnlessCpu;
using imtbl::audience::LinuxDeviceModel;
using imtbl::audience::WindowsDeviceModel;
}  // namespace

TEST(device_model_windows_is_the_product_then_the_maker_in_brackets) {
  CHECK_EQ(WindowsDeviceModel("GamingPC", "CyberPowerPC"), "GamingPC (CyberPowerPC)");
  CHECK_EQ(WindowsDeviceModel("ASUS TUF Gaming F15 FX507VV_FX507VV", "ASUSTeK COMPUTER INC."),
           "ASUS TUF Gaming F15 FX507VV_FX507VV (ASUSTeK COMPUTER INC.)");
  CHECK_EQ(WindowsDeviceModel("MS-7C95", "Micro-Star International Co., Ltd."), "MS-7C95 (Micro-Star International Co., Ltd.)");
  CHECK_EQ(WindowsDeviceModel("Jupiter", "Valve"), "Jupiter (Valve)");
}

TEST(device_model_windows_keeps_the_placeholders_a_maker_left_in_the_bios) {
  CHECK_EQ(WindowsDeviceModel("System Product Name", "ASUS"), "System Product Name (ASUS)");
  CHECK_EQ(WindowsDeviceModel("To Be Filled By O.E.M.", "To Be Filled By O.E.M."),
           "To Be Filled By O.E.M. (To Be Filled By O.E.M.)");
}

TEST(device_model_windows_with_a_missing_part) {
  CHECK_EQ(WindowsDeviceModel("Jupiter", ""), "Jupiter");
  CHECK_EQ(WindowsDeviceModel("", "ASUS"), "");  // a maker alone is not a model
  CHECK_EQ(WindowsDeviceModel("", ""), "");
  CHECK_EQ(WindowsDeviceModel("  Jupiter \r\n", " Valve\t"), "Jupiter (Valve)");
  CHECK_EQ(WindowsDeviceModel("   ", "Valve"), "");
}

TEST(device_model_linux_is_the_product_then_the_vendor_in_brackets) {
  // The DMI files end with a newline.
  CHECK_EQ(LinuxDeviceModel("Jupiter\n", "Valve\n"), "Jupiter (Valve)");
  CHECK_EQ(LinuxDeviceModel("Standard PC (Q35 + ICH9, 2009)\n", "QEMU\n"), "Standard PC (Q35 + ICH9, 2009) (QEMU)");
  // A placeholder is sent as it is, as on Windows.
  CHECK_EQ(LinuxDeviceModel("System Product Name\n", "ASUS\n"), "System Product Name (ASUS)");
  CHECK_EQ(LinuxDeviceModel("Jupiter\n", "\n"), "Jupiter");
  CHECK_EQ(LinuxDeviceModel("\n", "Valve\n"), "");  // a vendor alone is not a model
  CHECK_EQ(LinuxDeviceModel("", ""), "");
}

TEST(device_model_android_is_the_maker_then_the_model) {
  CHECK_EQ(AndroidDeviceModel("samsung", "SM-S948U"), "samsung SM-S948U");
  CHECK_EQ(AndroidDeviceModel("Google", "Pixel 8a"), "Google Pixel 8a");
  CHECK_EQ(AndroidDeviceModel("", "Pixel 8a"), "Pixel 8a");
  CHECK_EQ(AndroidDeviceModel("samsung", ""), "");
}

TEST(device_model_drops_the_engine_value_when_it_is_only_the_cpu) {
  CHECK_EQ(DeviceModelUnlessCpu("GenuineIntel|Intel(R) Core(TM) i9-14900HX", "GenuineIntel", "Intel(R) Core(TM) i9-14900HX"), "");
  CHECK_EQ(DeviceModelUnlessCpu("Apple|Apple M2 Max", "Apple", "Apple M2 Max"), "");
  CHECK_EQ(DeviceModelUnlessCpu("  Apple|Apple M2 Max \n", " Apple ", "Apple M2 Max"), "");
  // The engine adds the chipset after the brand, and writes "_" for a "|" in the brand when it does.
  CHECK_EQ(DeviceModelUnlessCpu("Qualcomm|Kryo|kalama", "Qualcomm", "Kryo"), "");
  CHECK_EQ(DeviceModelUnlessCpu("Vendor|Part_Two|chipset", "Vendor", "Part|Two"), "");
}

TEST(device_model_keeps_an_engine_value_that_is_more_than_the_cpu) {
  CHECK_EQ(DeviceModelUnlessCpu("Sony|PlayStation 5", "Sony", "AMD Zen 2 custom"), "Sony|PlayStation 5");
  CHECK_EQ(DeviceModelUnlessCpu("Apple|Apple M2 Max Pro", "Apple", "Apple M2 Max"), "Apple|Apple M2 Max Pro");
  CHECK_EQ(DeviceModelUnlessCpu(" MyConsole X ", "A", "B"), "MyConsole X");
  CHECK_EQ(DeviceModelUnlessCpu("", "A", "B"), "");
}
