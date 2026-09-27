# OpenVR SDK

Pinned upstream: ValveSoftware/openvr, tag **v2.5.1**.

- Repository: https://github.com/ValveSoftware/openvr/tree/v2.5.1
- Header: https://raw.githubusercontent.com/ValveSoftware/openvr/v2.5.1/headers/openvr.h
- Loader: https://raw.githubusercontent.com/ValveSoftware/openvr/v2.5.1/bin/win32/openvr_api.dll
- License: upstream LICENSE, retained verbatim.

SHA-256:

| File | SHA-256 |
| --- | --- |
| headers/openvr.h | 94E5545370159C85F87CD6E15DD3739F7C919FC7A6E869F5E4ED463533A07ED0 |
| bin/win32/openvr_api.dll | 6FED734924B4B38FAA6417A6C711E3A78D1B162B1FD3042B7D9908EC8D41D2B5 |

PAL4 is an x86 process. The loader is loaded dynamically only when VR is enabled;
SteamVR and the headset driver remain separately installed system components.
The release copies LICENSE to pal4_inject/OPENVR_LICENSE.txt.
