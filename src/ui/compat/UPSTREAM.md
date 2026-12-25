# air/OS Mobile Kit

`MobileKit.h` is a copy of [Mobile Kit version 6](https://github.com/airos-works/haiku/blob/bd3715eebdbf4347fdf7958493d2e3d8347cfe7c/headers/os/MobileKit.h)
from the air/OS Haiku fork. Pinning the header keeps the native controls
consistent across SDKs, including those that predate Mobile Kit.

Two additions are Summit's own. Put them in again after a refresh, until the
kit has them:

- `CardGrid::SetPin()` and `SetPinIcon()`, for the cards of pinned tabs;
- `Accessible.h` is also looked for as `private/interface/Accessible.h`, which
  is where Summit's build has it. Without that header the kit compiles, but its
  controls have no names for a screen reader.

Mobile Kit adapts outlines from [Material Design Icons 7.4.47](https://github.com/Templarian/MaterialDesign-SVG/tree/v7.4.47)
by Pictogrammers and contributors to Haiku BShape paths. The
outlines are licensed under Apache 2.0. The rest of the header is
distributed under the MIT license.
