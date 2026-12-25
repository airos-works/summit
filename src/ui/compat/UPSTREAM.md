# air/OS Mobile Kit

`MobileKit.h` is a copy of [Mobile Kit version 6](https://github.com/airos-works/haiku/blob/bd3715eebdbf4347fdf7958493d2e3d8347cfe7c/headers/os/MobileKit.h)
from the air/OS Haiku fork. Pinning the header keeps the native controls
consistent across SDKs, including those that predate Mobile Kit.

One addition is Summit's own: `CardGrid::SetPin()` and `SetPinIcon()`, for the
cards of pinned tabs. Put it in again after a refresh, until the kit has it.

Mobile Kit adapts outlines from [Material Design Icons 7.4.47](https://github.com/Templarian/MaterialDesign-SVG/tree/v7.4.47)
by Pictogrammers and contributors to Haiku BShape paths. The
outlines are licensed under Apache 2.0. The rest of the header is
distributed under the MIT license.
