#pragma once
#include "core/EnergySaver.h"

namespace summit {
// The machine's power for Energy Saver (#626): its ACPI batteries, as
// PowerStatus reads them (/dev/power/acpi_battery/N). On battery when one
// discharges; known when there is a battery at all. A few system calls.
energy::PowerState ReadPowerState();
}
