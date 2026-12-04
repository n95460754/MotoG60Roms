# hanoip XNU patches (xnu-12377)

The first six come unchanged from [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) `patches/xnu-12377/`
at commit `1dea4c6533b7d178e31292dac2dd1970ceebf487` (BSD-2-Clause-Patent,
Copyright (c) 2026 UniXNU contributors). sheng's whole series applies in order on top of the macOS 27.3 profile;
hanoip takes the prefix up to the 27 bring-up (`zzzz-sheng-ipados27-bringup.patch`: 4 KiB pmap and stack layout,
`unixnu_kernel_stack_shift` that XnuPrelink binds, start/sleh/cpu fixes) and the dyld pager release fix. sheng's
Wi-Fi, Bluetooth, AppSync and diagnostic patches are left out.

`non-apple-clang-ptrauth-auth-null.patch` is hanoip's (see the patch).
