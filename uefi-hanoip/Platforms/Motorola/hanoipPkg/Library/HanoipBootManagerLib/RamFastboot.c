/** @file
  RamFastboot: a fastboot device inside the hanoip UEFI, for the RAM-only macOS port.

  Motorola's ABL accepts at most 768 MiB per `fastboot boot`; the macOS RAM root is 1.7 GiB. Once our UEFI
  runs, this code speaks the fastboot protocol over the USB device controller (EFI_USBFN_IO_PROTOCOL from
  Qualcomm's UsbfnDwc3Dxe) and receives the RAM root straight into a buffer at the top of DRAM, so the
  large run below stays whole for XNU. Nothing is written to the phone's storage.

    fastboot getvar product            -> hanoip
    fastboot stage root.raw            -> download:<size> into the RAM buffer
    fastboot oem crc                   -> CRC32 of the received bytes (compare on the PC)
    fastboot continue                  -> publish the buffer (configuration table) and go on booting
    fastboot reboot                    -> cold reset

  The buffer is described by a UEFI configuration table (RAM_FASTBOOT_TABLE_GUID) that DarwinBoot reads to
  hand the RAM disk to XNU in place.

  Copyright (c) 2026, MotoG60Roms contributors. SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <IndustryStandard/Usb.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/UsbFunctionIo.h>

#include "RamFastboot.h"

#define FB_EP               1
#define FB_CMD_MAX          64
#define FB_RX_CHUNK         SIZE_1MB
#define FB_BUFFER_BYTES     SIZE_2GB
#define FB_BUFFER_ALIGN     SIZE_2MB

EFI_GUID  gRamFastbootTableGuid = RAM_FASTBOOT_TABLE_GUID;

//
// Descriptors: one configuration, one interface (class 0xFF, subclass 0x42, protocol 0x03 = fastboot),
// one bulk IN and one bulk OUT endpoint. The fastboot tool finds the interface by its class triple.
//
STATIC USB_DEVICE_DESCRIPTOR  mDeviceDescriptor = {
  sizeof (USB_DEVICE_DESCRIPTOR), USB_DESC_TYPE_DEVICE, 0x0200, 0, 0, 0, 64,
  0x18D1, 0x4EE0, 0x0100, 0, 0, 0, 1
};

#pragma pack(1)
typedef struct {
  USB_CONFIG_DESCRIPTOR       Config;
  USB_INTERFACE_DESCRIPTOR    Interface;
  USB_ENDPOINT_DESCRIPTOR     EndpointIn;
  USB_ENDPOINT_DESCRIPTOR     EndpointOut;
} FB_CONFIGURATION;
#pragma pack()

STATIC FB_CONFIGURATION  mConfiguration = {
  { sizeof (USB_CONFIG_DESCRIPTOR), USB_DESC_TYPE_CONFIG, sizeof (FB_CONFIGURATION), 1, 1, 0, 0x80, 250 },
  { sizeof (USB_INTERFACE_DESCRIPTOR), USB_DESC_TYPE_INTERFACE, 0, 0, 2, 0xFF, 0x42, 0x03, 0 },
  { sizeof (USB_ENDPOINT_DESCRIPTOR), USB_DESC_TYPE_ENDPOINT, 0x80 | FB_EP, USB_ENDPOINT_BULK, 512, 0 },
  { sizeof (USB_ENDPOINT_DESCRIPTOR), USB_DESC_TYPE_ENDPOINT, FB_EP, USB_ENDPOINT_BULK, 512, 0 },
};

typedef struct {
  EFI_USBFN_IO_PROTOCOL    *Fn;
  UINT8                    *RxBuffer;
  UINT8                    *TxBuffer;
  BOOLEAN                  RxPending;
  BOOLEAN                  TxPending;
  UINT8                    *Ram;           // the 2 GiB receive buffer
  UINT64                   RamBytes;
  UINT64                   Received;       // bytes of the last download
  UINT64                   Expected;       // bytes still expected in DATA phase
  BOOLEAN                  InData;
  BOOLEAN                  Done;
  UINT64                   LastReport;
} FB;

//
// RAM buffer: the top FB_BUFFER_BYTES of the highest conventional run, reserved so that nothing else (and
// later XNU's VM) takes it.
//
STATIC
EFI_STATUS
FbAllocateRam (
  OUT FB  *Fb
  )
{
  EFI_STATUS             Status;
  UINTN                  Size = 0, Key, DescSize;
  UINT32                 Version;
  EFI_MEMORY_DESCRIPTOR  *Map, *Desc;
  EFI_PHYSICAL_ADDRESS   Best = 0, Base;

  Status = gBS->GetMemoryMap (&Size, NULL, &Key, &DescSize, &Version);
  if (Status != EFI_BUFFER_TOO_SMALL) {
    return Status;
  }
  Size += 16 * DescSize;
  Map   = AllocatePool (Size);
  if (Map == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }
  Status = gBS->GetMemoryMap (&Size, Map, &Key, &DescSize, &Version);
  if (EFI_ERROR (Status)) {
    FreePool (Map);
    return Status;
  }
  for (Desc = Map; (UINT8 *)Desc < (UINT8 *)Map + Size; Desc = NEXT_MEMORY_DESCRIPTOR (Desc, DescSize)) {
    UINT64  End = Desc->PhysicalStart + EFI_PAGES_TO_SIZE (Desc->NumberOfPages);
    if ((Desc->Type == EfiConventionalMemory) && (EFI_PAGES_TO_SIZE (Desc->NumberOfPages) >= FB_BUFFER_BYTES + FB_BUFFER_ALIGN) && (End > Best)) {
      Best = End;
    }
  }
  FreePool (Map);
  if (Best == 0) {
    return EFI_OUT_OF_RESOURCES;
  }
  Base   = (Best - FB_BUFFER_BYTES) & ~((EFI_PHYSICAL_ADDRESS)FB_BUFFER_ALIGN - 1);
  Status = gBS->AllocatePages (AllocateAddress, EfiReservedMemoryType, EFI_SIZE_TO_PAGES (FB_BUFFER_BYTES), &Base);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Fb->Ram      = (UINT8 *)(UINTN)Base;
  Fb->RamBytes = FB_BUFFER_BYTES;
  return EFI_SUCCESS;
}

STATIC
VOID
FbQueueRx (
  IN FB  *Fb
  )
{
  UINTN  Bytes;

  if (Fb->RxPending) {
    return;
  }
  Bytes = Fb->InData ? (UINTN)MIN (Fb->Expected, (UINT64)FB_RX_CHUNK) : FB_RX_CHUNK;
  if (Bytes == 0) {
    return;
  }
  if (!EFI_ERROR (Fb->Fn->Transfer (Fb->Fn, FB_EP, EfiUsbEndpointDirectionDeviceRx, &Bytes, Fb->RxBuffer))) {
    Fb->RxPending = TRUE;
  }
}

//
// Send one fastboot reply and wait until the controller has taken it.
//
STATIC
VOID
FbReply (
  IN FB           *Fb,
  IN CONST CHAR8  *Format,
  ...
  )
{
  VA_LIST                    Args;
  UINTN                      Length;
  EFI_USBFN_MESSAGE          Message;
  EFI_USBFN_MESSAGE_PAYLOAD  Payload;
  UINTN                      PayloadSize;
  UINTN                      Spins;

  VA_START (Args, Format);
  Length = AsciiVSPrint ((CHAR8 *)Fb->TxBuffer, FB_CMD_MAX + 1, Format, Args);
  VA_END (Args);

  Fb->TxPending = TRUE;
  if (EFI_ERROR (Fb->Fn->Transfer (Fb->Fn, FB_EP, EfiUsbEndpointDirectionDeviceTx, &Length, Fb->TxBuffer))) {
    Fb->TxPending = FALSE;
    return;
  }
  for (Spins = 0; Fb->TxPending && Spins < 2000000; Spins++) {
    PayloadSize = sizeof (Payload);
    if (EFI_ERROR (Fb->Fn->EventHandler (Fb->Fn, &Message, &PayloadSize, &Payload))) {
      continue;
    }
    if (Message == EfiUsbMsgEndpointStatusChangedTx) {
      Fb->TxPending = FALSE;
    } else if (Message == EfiUsbMsgEndpointStatusChangedRx) {
      Fb->RxPending = FALSE;     // a command cannot arrive before our reply; nothing to keep
    } else if ((Message == EfiUsbMsgBusEventReset) || (Message == EfiUsbMsgBusEventDetach)) {
      Fb->TxPending = FALSE;
      Fb->RxPending = FALSE;
    }
  }
}

STATIC
VOID
FbCommand (
  IN FB     *Fb,
  IN CHAR8  *Cmd
  )
{
  UINT64  Size;

  Print (L"fastboot: %a\n", Cmd);
  if (AsciiStrnCmp (Cmd, "getvar:", 7) == 0) {
    CHAR8  *Var = Cmd + 7;
    if (AsciiStrCmp (Var, "version") == 0) {
      FbReply (Fb, "OKAY0.4");
    } else if (AsciiStrCmp (Var, "product") == 0) {
      FbReply (Fb, "OKAYhanoip");
    } else if (AsciiStrCmp (Var, "variant") == 0) {
      FbReply (Fb, "OKAYramfastboot");
    } else if (AsciiStrCmp (Var, "max-download-size") == 0) {
      FbReply (Fb, "OKAY0x%lx", Fb->RamBytes);
    } else if ((AsciiStrCmp (Var, "is-userspace") == 0) || (AsciiStrCmp (Var, "is-logical:") == 0)) {
      FbReply (Fb, "OKAYno");
    } else if (AsciiStrCmp (Var, "unlocked") == 0) {
      FbReply (Fb, "OKAYyes");
    } else {
      FbReply (Fb, "FAILunknown variable");
    }
  } else if (AsciiStrnCmp (Cmd, "download:", 9) == 0) {
    Size = AsciiStrHexToUint64 (Cmd + 9);
    if ((Size == 0) || (Size > Fb->RamBytes)) {
      FbReply (Fb, "FAILsize 0x%lx over 0x%lx", Size, Fb->RamBytes);
      return;
    }
    Fb->Expected   = Size;
    Fb->Received   = 0;
    Fb->InData     = TRUE;
    Fb->LastReport = 0;
    Print (L"RamFastboot: receiving %ld MiB into RAM at 0x%lx\n", Size >> 20, (UINT64)(UINTN)Fb->Ram);
    FbReply (Fb, "DATA%08lx", Size);
  } else if (AsciiStrCmp (Cmd, "oem crc") == 0) {
    UINT32  Crc = 0;
    gBS->CalculateCrc32 (Fb->Ram, (UINTN)Fb->Received, &Crc);
    Print (L"RamFastboot: %ld bytes, CRC32 %08x\n", Fb->Received, Crc);
    FbReply (Fb, "INFObytes=%ld crc32=%08x", Fb->Received, Crc);
    FbReply (Fb, "OKAY");
  } else if ((AsciiStrCmp (Cmd, "continue") == 0) || (AsciiStrCmp (Cmd, "boot") == 0)) {
    FbReply (Fb, "OKAY");
    Fb->Done = TRUE;
  } else if (AsciiStrnCmp (Cmd, "reboot", 6) == 0) {
    FbReply (Fb, "OKAY");
    gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
  } else {
    FbReply (Fb, "FAILunknown command");
  }
}

STATIC
VOID
FbReceived (
  IN FB     *Fb,
  IN UINTN  Bytes
  )
{
  CHAR8  Cmd[FB_CMD_MAX + 1];

  if (Fb->InData) {
    Bytes = (UINTN)MIN ((UINT64)Bytes, Fb->Expected);
    CopyMem (Fb->Ram + Fb->Received, Fb->RxBuffer, Bytes);
    Fb->Received += Bytes;
    Fb->Expected -= Bytes;
    if (Fb->Received - Fb->LastReport >= SIZE_64MB) {
      Fb->LastReport = Fb->Received;
      Print (L"RamFastboot: %ld MiB\n", Fb->Received >> 20);
    }
    if (Fb->Expected == 0) {
      Fb->InData = FALSE;
      Print (L"RamFastboot: received %ld bytes\n", Fb->Received);
      FbReply (Fb, "OKAY");
    }
    return;
  }
  Bytes = MIN (Bytes, (UINTN)FB_CMD_MAX);
  CopyMem (Cmd, Fb->RxBuffer, Bytes);
  Cmd[Bytes] = '\0';
  FbCommand (Fb, Cmd);
}

EFI_STATUS
RamFastbootRun (
  VOID
  )
{
  EFI_STATUS                 Status;
  FB                         Fb;
  EFI_USB_ENDPOINT_DESCRIPTOR  *Endpoints[2];
  EFI_USB_INTERFACE_INFO     InterfaceInfo;
  EFI_USB_INTERFACE_INFO     *InterfaceTable[1];
  EFI_USB_CONFIG_INFO        ConfigInfo;
  EFI_USB_CONFIG_INFO        *ConfigTable[1];
  EFI_USB_DEVICE_INFO        DeviceInfo;
  EFI_USBFN_MESSAGE          Message;
  EFI_USBFN_MESSAGE_PAYLOAD  Payload;
  UINTN                      PayloadSize;
  RAM_FASTBOOT_TABLE         *Table;

  ZeroMem (&Fb, sizeof (Fb));
  Status = gBS->LocateProtocol (&gEfiUsbFunctionIoProtocolGuid, NULL, (VOID **)&Fb.Fn);
  if (EFI_ERROR (Status)) {
    Print (L"RamFastboot: no USB function controller (%r)\n", Status);
    return Status;
  }
  Status = FbAllocateRam (&Fb);
  if (EFI_ERROR (Status)) {
    Print (L"RamFastboot: cannot reserve the RAM buffer (%r)\n", Status);
    return Status;
  }
  if (EFI_ERROR (Fb.Fn->AllocateTransferBuffer (Fb.Fn, FB_RX_CHUNK, (VOID **)&Fb.RxBuffer)) ||
      EFI_ERROR (Fb.Fn->AllocateTransferBuffer (Fb.Fn, FB_CMD_MAX + 1, (VOID **)&Fb.TxBuffer)))
  {
    Print (L"RamFastboot: no transfer buffers\n");
    return EFI_OUT_OF_RESOURCES;
  }

  Endpoints[0]                    = (EFI_USB_ENDPOINT_DESCRIPTOR *)&mConfiguration.EndpointIn;
  Endpoints[1]                    = (EFI_USB_ENDPOINT_DESCRIPTOR *)&mConfiguration.EndpointOut;
  InterfaceInfo.InterfaceDescriptor     = (EFI_USB_INTERFACE_DESCRIPTOR *)&mConfiguration.Interface;
  InterfaceInfo.EndpointDescriptorTable = Endpoints;
  InterfaceTable[0]               = &InterfaceInfo;
  ConfigInfo.ConfigDescriptor     = (EFI_USB_CONFIG_DESCRIPTOR *)&mConfiguration.Config;
  ConfigInfo.InterfaceInfoTable   = InterfaceTable;
  ConfigTable[0]                  = &ConfigInfo;
  DeviceInfo.DeviceDescriptor     = (EFI_USB_DEVICE_DESCRIPTOR *)&mDeviceDescriptor;
  DeviceInfo.ConfigInfoTable      = ConfigTable;

  Status = Fb.Fn->ConfigureEnableEndpoints (Fb.Fn, &DeviceInfo);
  if (EFI_ERROR (Status)) {
    Print (L"RamFastboot: ConfigureEnableEndpoints %r\n", Status);
    return Status;
  }
  Print (L"RamFastboot ready: RAM buffer 0x%lx, %ld MiB.\n", (UINT64)(UINTN)Fb.Ram, Fb.RamBytes >> 20);
  Print (L"On the PC:  fastboot getvar product   /   fastboot stage FILE   /   fastboot continue\n");

  while (!Fb.Done) {
    FbQueueRx (&Fb);
    PayloadSize = sizeof (Payload);
    Status      = Fb.Fn->EventHandler (Fb.Fn, &Message, &PayloadSize, &Payload);
    if (EFI_ERROR (Status)) {
      continue;
    }
    switch (Message) {
      case EfiUsbMsgEndpointStatusChangedRx:
        Fb.RxPending = FALSE;
        if (Payload.utr.TransferStatus == UsbTransferStatusComplete) {
          FbReceived (&Fb, Payload.utr.BytesTransferred);
        }
        break;
      case EfiUsbMsgEndpointStatusChangedTx:
        Fb.TxPending = FALSE;
        break;
      case EfiUsbMsgBusEventReset:
      case EfiUsbMsgBusEventDetach:
        Fb.RxPending = FALSE;
        Fb.InData    = FALSE;
        break;
      default:
        break;
    }
  }

  //
  // Publish the buffer for DarwinBoot: base, capacity and the size of the last download.
  //
  Table = AllocateRuntimePool (sizeof (RAM_FASTBOOT_TABLE));
  if (Table != NULL) {
    Table->Magic    = RAM_FASTBOOT_TABLE_MAGIC;
    Table->Base     = (UINT64)(UINTN)Fb.Ram;
    Table->Capacity = Fb.RamBytes;
    Table->Size     = Fb.Received;
    gBS->CalculateCrc32 (Fb.Ram, (UINTN)Fb.Received, &Table->Crc32);
    gBS->InstallConfigurationTable (&gRamFastbootTableGuid, Table);
    Print (L"RamFastboot: published %ld bytes at 0x%lx (CRC32 %08x)\n", Table->Size, Table->Base, Table->Crc32);
  }
  return EFI_SUCCESS;
}
