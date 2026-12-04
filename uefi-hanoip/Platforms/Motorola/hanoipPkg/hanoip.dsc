##
#  Copyright (c) 2011 - 2022, ARM Limited. All rights reserved.
#  Copyright (c) 2014, Linaro Limited. All rights reserved.
#  Copyright (c) 2015 - 2020, Intel Corporation. All rights reserved.
#  Copyright (c) 2018, Bingxing Wang. All rights reserved.
#  Copyright (c) Microsoft Corporation.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

################################################################################
#
# Defines Section - statements that will be processed to create a Makefile.
#
################################################################################
[Defines]
  PLATFORM_NAME                  = hanoip
  PLATFORM_GUID                  = 6A1F3C2E-8B4D-4E7A-9C51-0D2E7F64B930
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
  OUTPUT_DIRECTORY               = Build/hanoipPkg
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = RELEASE|DEBUG
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = hanoipPkg/hanoip.fdf
  # hanoip: start with the panel ABL already lit (simple framebuffer, no panel XML needed).
  # Set to 1 only after the panel XML is extracted from the phone's own UEFI/XBL.
  USE_CUSTOM_DISPLAY_DRIVER      = 0

  #
  # 0 = SM7150
  # 1 = SM7150-AB
  # 2 = SM7150-AC
  #
  SOC_TYPE                       = 2

!include MooreaPkg/MooreaPkg.dsc.inc

[PcdsFixedAtBuild]
  #
  # hanoip (Moto G60, XT2135) porting notes:
  #   - SoC is the same SM7150-AC ("Moorea") as surya, so MooreaPkg is reused unchanged.
  #   - Everything below that is board specific (memory map, panel, SMBIOS) MUST be checked
  #     against the phone itself: tools/dtb-to-memorymap.py turns its stock DTB into MemoryMapLib rows.
  #
  #
  # DDR Memory
  #
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x80000000

  #
  # UEFI Stack
  #
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0x9FF90000
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x40000

  #
  # SMBIOS
  #
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemManufacturer|"Motorola"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemModel|"moto g60"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailModel|"hanoip"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailSku|"XT2135-2"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemBoardModel|"hanoip"

  #
  # Simple Frame Buffer
  #
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferWidth|1080
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferHeight|2460
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferColorDepth|32

  #
  # Platform PEI
  #
  gQcomPkgTokenSpaceGuid.PcdPlatformType|"WP"

[LibraryClasses]
  #
  # Memory Libraries
  #
  MemoryMapLib|hanoipPkg/Library/MemoryMapLib/MemoryMapLib.inf

  #
  # QCOM Libraries
  #
  ConfigurationMapLib|hanoipPkg/Library/ConfigurationMapLib/ConfigurationMapLib.inf

  #
  # hanoip: CPU and memory report on the "no OS" screen (macOS port, phase 2)
  #
  DeviceBootManagerLib|hanoipPkg/Library/HanoipBootManagerLib/HanoipBootManagerLib.inf

!ifdef UNIXNU
  UniXNULib|UniXNUPkg/Library/UniXNULib/UniXNULib.inf
!endif

[Components]
  #
  # ACPI Tables
  #
  hanoip/AcpiTables.inf

!ifdef UNIXNU
  #
  # UniXNU boot chain (only in builds through `unixnu build firmware`, which defines UNIXNU and adds the
  # UniXNUPkg and DarwinBootPkg package paths): boot menu, boot option, the payload's RAM disk, XNU loader.
  #
  UniXNUPkg/Application/UniXNU/UniXNU.inf
  UniXNUPkg/Driver/UniXNUDxe/UniXNUDxe.inf
  UniXNUPkg/Driver/UniXNURamDiskDxe/UniXNURamDiskDxe.inf
  DarwinBootPkg/Driver/DarwinBoot.inf
!endif
