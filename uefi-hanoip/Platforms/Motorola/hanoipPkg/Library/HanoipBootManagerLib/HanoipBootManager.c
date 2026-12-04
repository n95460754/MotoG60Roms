#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/DeviceBootManagerLib.h>
#include <Library/RfsProtectionLib.h>
#include <Protocol/EFIScm.h>
#include <Library/UefiLib.h>
#include <Library/MemoryAllocationLib.h>

#include "RamFastboot.h"

//
// hanoip (Moto G60) port: derived from QcomPkg's PlatformBootManagerLib. The only change is
// DeviceBootManagerUnableToBoot(): with no OS to boot (the normal case for now), it prints what the
// macOS port needs to know about this phone and keeps it on screen for 60 seconds:
//   - the CPU's ID registers: 16 KiB pages (TGran16) and pointer authentication (APA/API/GPA/GPI);
//   - the UEFI memory map: free RAM, the largest free run, and how the Motorola debug region is mapped.
//

#define READ_SYSREG(Name) ({ UINT64 _v; __asm__ volatile ("mrs %0, " #Name : "=r" (_v)); _v; })
#define FIELD(Value, Shift) ((UINTN)(((Value) >> (Shift)) & 0xF))

STATIC
VOID
HanoipPrintCpu (VOID)
{
  UINT64 Midr  = READ_SYSREG (MIDR_EL1);
  UINT64 Mpidr = READ_SYSREG (MPIDR_EL1);
  UINT64 Mmfr0 = READ_SYSREG (ID_AA64MMFR0_EL1);
  UINT64 Isar0 = READ_SYSREG (ID_AA64ISAR0_EL1);
  UINT64 Isar1 = READ_SYSREG (ID_AA64ISAR1_EL1);
  UINTN  Part  = (UINTN)((Midr >> 4) & 0xFFF);
  UINTN  Tg16  = FIELD (Mmfr0, 20);
  BOOLEAN Pac  = FIELD (Isar1, 4) || FIELD (Isar1, 8) || FIELD (Isar1, 24) || FIELD (Isar1, 28);

  Print (L"== hanoip macOS port: CPU check ==\n");
  Print (L"MIDR %016lx (part %03x: %s)  MPIDR %lx\n", Midr, Part,
         Part == 0x805 ? L"Kryo 470 Silver/A55" : Part == 0x804 ? L"Kryo 470 Gold/A76" :
         Part == 0xD05 ? L"Cortex-A55" : Part == 0xD0B ? L"Cortex-A76" : L"?", Mpidr & 0xFFFFFF);
  Print (L"ID_AA64MMFR0 %016lx\n", Mmfr0);
  Print (L"ID_AA64ISAR0 %016lx\n", Isar0);
  Print (L"ID_AA64ISAR1 %016lx\n", Isar1);
  Print (L"16K pages (TGran16=%d): %s\n", Tg16, Tg16 ? L"YES - macOS can run" : L"NO - macOS cannot run");
  Print (L"Pointer auth: %s\n", Pac ? L"present" : L"absent (expected: pacfix + a76emu)");
  Print (L"JSCVT=%d LRCPC=%d FRINTTS=%d SB=%d FlagM=%d\n",
         FIELD (Isar1, 12), FIELD (Isar1, 20), FIELD (Isar1, 32), FIELD (Isar1, 36), FIELD (Isar0, 52));
}

STATIC
VOID
HanoipPrintMemory (VOID)
{
  EFI_STATUS             Status;
  UINTN                  Size = 0, Key, DescSize;
  UINT32                 DescVersion;
  EFI_MEMORY_DESCRIPTOR *Map = NULL, *Desc;
  UINT64                 Free = 0, Total = 0, BestBase = 0, BestSize = 0;
  UINT64                 RunBase = 0, RunSize = 0;
  INTN                   MmiType = -1;

  Status = gBS->GetMemoryMap (&Size, NULL, &Key, &DescSize, &DescVersion);
  if (Status != EFI_BUFFER_TOO_SMALL) {
    Print (L"GetMemoryMap: %r\n", Status);
    return;
  }
  Size += 16 * DescSize;
  Map = AllocatePool (Size);
  if (Map == NULL) {
    return;
  }
  Status = gBS->GetMemoryMap (&Size, Map, &Key, &DescSize, &DescVersion);
  if (EFI_ERROR (Status)) {
    Print (L"GetMemoryMap: %r\n", Status);
    FreePool (Map);
    return;
  }

  for (Desc = Map; (UINT8 *)Desc < (UINT8 *)Map + Size; Desc = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Desc + DescSize)) {
    UINT64 Bytes = EFI_PAGES_TO_SIZE (Desc->NumberOfPages);
    BOOLEAN Usable = Desc->Type == EfiConventionalMemory || Desc->Type == EfiBootServicesCode ||
                     Desc->Type == EfiBootServicesData || Desc->Type == EfiLoaderCode || Desc->Type == EfiLoaderData;
    if (Desc->Type != EfiMemoryMappedIO && Desc->Type != EfiMemoryMappedIOPortSpace) {
      Total += Bytes;
    }
    if (Desc->PhysicalStart <= 0xAF000000 && 0xAF000000 < Desc->PhysicalStart + Bytes) {
      MmiType = (INTN)Desc->Type;
    }
    if (!Usable) {
      continue;
    }
    Free += Bytes;
    // Map entries are sorted by address: merge adjacent usable ones into runs.
    if (RunSize != 0 && RunBase + RunSize == Desc->PhysicalStart) {
      RunSize += Bytes;
    } else {
      RunBase = Desc->PhysicalStart;
      RunSize = Bytes;
    }
    if (RunSize > BestSize) {
      BestBase = RunBase;
      BestSize = RunSize;
    }
  }
  FreePool (Map);

  Print (L"== Memory (UEFI map) ==\n");
  Print (L"RAM described %ld MiB, usable after boot %ld MiB\n", Total >> 20, Free >> 20);
  Print (L"Largest usable run %lx..%lx = %ld MiB\n", BestBase, BestBase + BestSize, BestSize >> 20);
  Print (L"Motorola debug/ramoops 0xAF000000: %s (type %d)\n",
         MmiType < 0 ? L"NOT in map (ok)" :
         (MmiType == EfiConventionalMemory || MmiType == EfiBootServicesData || MmiType == EfiBootServicesCode)
           ? L"USABLE - BAD, must be reserved" : L"reserved (ok)", MmiType);
}

STATIC
VOID
DummyNotify (
  IN EFI_EVENT Event,
  IN VOID     *Context) 
{
  return;
}

EFI_HANDLE
EFIAPI
DeviceBootManagerBeforeConsole (
  OUT EFI_DEVICE_PATH_PROTOCOL  **DevicePath,
  OUT BDS_CONSOLE_CONNECT_ENTRY **PlatformConsoles)
{
  return NULL;
}

EFI_DEVICE_PATH_PROTOCOL**
EFIAPI
DeviceBootManagerAfterConsole ()
{
  EFI_STATUS Status;
  EFI_EVENT  InitEvent;

  // Create SD Card Init Event
  Status = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, DummyNotify, NULL, &gSdCardInitGuid, &InitEvent);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to Create SD Card Init Event! Status = %r\n", __FUNCTION__, Status));
    return NULL;
  }

  // Init SD Card
  gBS->SignalEvent (InitEvent);
  gBS->CloseEvent  (InitEvent);

  return NULL;
}

EFI_DEVICE_PATH_PROTOCOL**
EFIAPI
DeviceBootManagerOnDemandConInConnect ()
{
  return NULL;
}

VOID
EFIAPI
DeviceBootManagerProcessBootCompletion (OUT EFI_BOOT_MANAGER_LOAD_OPTION *BootOption)
{
  return;
}

EFI_STATUS
EFIAPI
DeviceBootManagerPriorityBoot (IN OUT EFI_BOOT_MANAGER_LOAD_OPTION *BootOption)
{
  return EFI_SUCCESS;
}

VOID
EFIAPI
DeviceBootManagerUnableToBoot ()
{
  gST->ConOut->ClearScreen (gST->ConOut);
  HanoipPrintCpu ();
  Print (L"\n");
  HanoipPrintMemory ();
  Print (L"\n");
  //
  // RamFastboot: our own fastboot over USB, without the ABL's 768 MiB limit. It returns when the PC sends
  // `fastboot continue`; for now (no OS yet) the normal no-OS path follows and powers the phone off.
  //
  if (EFI_ERROR (RamFastbootRun ())) {
    Print (L"\nTake a photo of this screen. Power-off in 60 seconds.\n");
    gBS->Stall (60 * 1000 * 1000);
  }
}

STATIC
VOID
ExitBootServicesCallback (
  IN EFI_EVENT Event,
  IN VOID     *Context)
{
  EFI_STATUS Status;
  QCOM_SCM_PROTOCOL *ScmProtocol;

  // Locate SCM Protocol
  Status = gBS->LocateProtocol (&gQcomScmProtocolGuid, NULL, (VOID *)&ScmProtocol);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to Locate SCM Protocol! Status = %r\n", __FUNCTION__, Status));
    return;
  }

  // Call Exit Boot Services Callback
  Status = ScmProtocol->ScmExitBootServicesHandler(ScmProtocol);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to Call Exit Boot Services Callback! Status = %r\n", __FUNCTION__, Status));
    return;
  }

  return;
}

STATIC
VOID
EFIAPI
RegisterEBSCallback ()
{
  EFI_STATUS Status;
  EFI_EVENT  EBSEvent;

  // Create Exit Boot Services Event
  Status = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, ExitBootServicesCallback, NULL, &gEfiEventExitBootServicesGuid, &EBSEvent);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to Create ExitBootServices Event! Status = %r\n", __FUNCTION__, Status));
  }

  return;
}

VOID
EFIAPI
DeviceBootManagerBdsEntry ()
{
  // Protect Shared RFS Area
  ProtectRfsSharedArea ();

  // Register EBS Callback
  RegisterEBSCallback ();
}
