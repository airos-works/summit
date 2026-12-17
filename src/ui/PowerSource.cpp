// Energy Saver's power source on air/OS (#626): the ACPI battery driver's
// devices, as the PowerStatus application reads them.
#include "PowerSource.h"
#include <Directory.h>
#include <Drivers.h>
#include <Entry.h>
#include <Path.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace summit {
namespace {
// The driver's interface (headers/private/device/power_managment.h).
enum : uint32 {
    kIdentifyDevice = B_DEVICE_OP_CODES_END + 20001,
    kGetBatteryInfo,
};
constexpr uint32 kMagicACPIBatteryID = 17822;
constexpr uint32 kBatteryDischarging = 0x01;
struct AcpiBatteryInfo {
    uint32 state;
    uint32 currentRate;
    uint32 capacity;
    uint32 voltage;
};

void ReadBatteries(const char* path, energy::PowerState& power, int depth)
{
    BDirectory directory(path);
    BEntry entry;
    while (directory.GetNextEntry(&entry) == B_OK) {
        BPath child;
        if (entry.GetPath(&child) != B_OK) continue;
        if (entry.IsDirectory()) {
            if (depth < 3) ReadBatteries(child.Path(), power, depth + 1);
            continue;
        }
        const int device = open(child.Path(), O_RDONLY);
        if (device < 0) continue;
        uint32 magic = 0;
        AcpiBatteryInfo info {};
        if (ioctl(device, kIdentifyDevice, &magic, sizeof(magic)) == 0 && magic == kMagicACPIBatteryID
            && ioctl(device, kGetBatteryInfo, &info, sizeof(info)) == 0) {
            power.known = true;
            if (info.state & kBatteryDischarging) power.onBattery = true;
        }
        close(device);
    }
}
}

energy::PowerState ReadPowerState()
{
    energy::PowerState power;
    ReadBatteries("/dev/power", power, 0);
    return power;
}
}
