  INF MdeModulePkg/Core/Dxe/DxeMain.inf
  INF MdeModulePkg/Universal/PCD/Dxe/Pcd.inf
  INF ArmPkg/Drivers/CpuDxe/CpuDxe.inf
  INF MdeModulePkg/Core/RuntimeDxe/RuntimeDxe.inf
  INF MdeModulePkg/Universal/SecurityStubDxe/SecurityStubDxe.inf

  INF Binaries/hanoip/QcomPkg/Drivers/TzDxe/ScmDxeLA.inf
  INF Binaries/hanoip/QcomPkg/Drivers/TzDxe/TzDxeLA.inf

  INF MdeModulePkg/Universal/WatchdogTimerDxe/WatchdogTimer.inf
  INF MdeModulePkg/Universal/CapsuleRuntimeDxe/CapsuleRuntimeDxe.inf
  INF MdeModulePkg/Universal/ReportStatusCodeRouter/RuntimeDxe/ReportStatusCodeRouterRuntimeDxe.inf
  INF MdeModulePkg/Universal/StatusCodeHandler/RuntimeDxe/StatusCodeHandlerRuntimeDxe.inf
  INF MdeModulePkg/Universal/Variable/RuntimeDxe/VariableRuntimeDxe.inf
  INF EmbeddedPkg/EmbeddedMonotonicCounter/EmbeddedMonotonicCounter.inf
  INF EmbeddedPkg/SimpleTextInOutSerial/SimpleTextInOutSerial.inf
  INF MdeModulePkg/Universal/ResetSystemRuntimeDxe/ResetSystemRuntimeDxe.inf
  INF EmbeddedPkg/RealTimeClockRuntimeDxe/RealTimeClockRuntimeDxe.inf
  INF EmbeddedPkg/MetronomeDxe/MetronomeDxe.inf
  INF MdeModulePkg/Universal/PrintDxe/PrintDxe.inf
  INF MdeModulePkg/Universal/DevicePathDxe/DevicePathDxe.inf
  INF MdeModulePkg/Universal/Console/ConPlatformDxe/ConPlatformDxe.inf
  INF MdeModulePkg/Universal/Console/ConSplitterDxe/ConSplitterDxe.inf
  INF MdeModulePkg/Universal/Console/GraphicsConsoleDxe/GraphicsConsoleDxe.inf
  INF MdeModulePkg/Universal/HiiDatabaseDxe/HiiDatabaseDxe.inf

  INF Binaries/hanoip/QcomPkg/Drivers/EnvDxe/EnvDxe.inf

  INF ArmPkg/Drivers/ArmGicDxe/ArmGicDxe.inf
  INF ArmPkg/Drivers/TimerDxe/TimerDxe.inf

  INF Binaries/hanoip/QcomPkg/Drivers/ChipInfoDxe/ChipInfoDxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/SmemDxe/SmemDxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/ULogDxe/ULogDxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/NpaDxe/NpaDxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/CmdDbDxe/CmdDbDxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/RpmhDxe/RpmhDxe.inf
!if $(USE_CUSTOM_DISPLAY_DRIVER) == 1
  INF Binaries/hanoip/QcomPkg/Drivers/CPRDxe/CPRDxe.inf
!endif
  INF Binaries/hanoip/QcomPkg/Drivers/PdcDxe/PdcDxe.inf

  INF MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf
  INF MdeModulePkg/Universal/Disk/PartitionDxe/PartitionDxe.inf
  INF FatPkg/EnhancedFatDxe/Fat.inf
  INF MdeModulePkg/Universal/Disk/UnicodeCollation/EnglishDxe/EnglishDxe.inf

!ifdef UNIXNU
  # UniXNU boot chain (see hanoip.dsc)
  INF UniXNUPkg/Application/UniXNU/UniXNU.inf
  INF UniXNUPkg/Driver/UniXNUDxe/UniXNUDxe.inf
  INF UniXNUPkg/Driver/UniXNURamDiskDxe/UniXNURamDiskDxe.inf
  INF DarwinBootPkg/Driver/DarwinBoot.inf
!endif

  INF Binaries/hanoip/QcomPkg/Drivers/DALSYSDxe/DALSYSDxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/ClockDxe/ClockDxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/HALIOMMUDxe/HALIOMMUDxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/HWIODxe/HWIODxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/GpiDxe/GpiDxe.inf
!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/I2CDxe/I2CDxe.inf
!endif
  INF Binaries/hanoip/QcomPkg/Drivers/SPMIDxe/SPMIDxe.inf
!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/SdccDxe/SdccDxe.inf
!endif
!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/UFSDxe/UFSDxe.inf
!endif
  INF Binaries/hanoip/QcomPkg/Drivers/TLMMDxe/TLMMDxe.inf

!if $(USE_CUSTOM_DISPLAY_DRIVER) == 1
  INF Binaries/hanoip/QcomPkg/Drivers/DisplayDxe/DisplayDxe.inf
  INF QcomPkg/Drivers/DisplayReEnablerDxe/DisplayReEnablerDxe.inf
!else
  INF SiliciumPkg/Drivers/SimpleFbDxe/SimpleFbDxe.inf
!endif

  INF Binaries/hanoip/QcomPkg/Drivers/PlatformInfoDxe/PlatformInfoDxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/ButtonsDxe/ButtonsDxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/PmicDxe/PmicDxeLa.inf
!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/ChargerExDxe/ChargerExDxe.inf
!endif
!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/QcomChargerDxe/QcomChargerDxeLA.inf
!endif
!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/UsbPwrCtrlDxe/UsbPwrCtrlDxe.inf
!endif
!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/AdcDxe/AdcDxe.inf
!endif
!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/TsensDxe/TsensDxe.inf
!endif
!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/LimitsDxe/LimitsDxe.inf
!endif
!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/DDRInfoDxe/DDRInfoDxe.inf
!endif
!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/UsbfnDwc3Dxe/UsbfnDwc3Dxe.inf
!endif

!ifndef HANOIP_MINIMAL
  INF MdeModulePkg/Bus/Usb/UsbBusDxe/UsbBusDxe.inf
!endif
!ifndef HANOIP_MINIMAL
  INF MdeModulePkg/Bus/Usb/UsbKbDxe/UsbKbDxe.inf
!endif
!ifndef HANOIP_MINIMAL
  INF MdeModulePkg/Bus/Usb/UsbMassStorageDxe/UsbMassStorageDxe.inf
!endif

!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/UsbMsdDxe/UsbMsdDxe.inf
!endif
!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/UsbDeviceDxe/UsbDeviceDxe.inf
!endif
!ifndef HANOIP_MINIMAL
  INF Binaries/hanoip/QcomPkg/Drivers/UsbConfigDxe/UsbConfigDxe.inf
!endif
  INF Binaries/hanoip/QcomPkg/Drivers/HashDxe/HashDxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/CipherDxe/CipherDxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/RNGDxe/RngDxe.inf

  INF MdeModulePkg/Universal/BdsDxe/BdsDxe.inf

  # INF Binaries/hanoip/QcomPkg/Drivers/PILDxe/PILDxe.inf
  INF Binaries/hanoip/QcomPkg/Drivers/ShmBridgeDxe/ShmBridgeDxeLA.inf
