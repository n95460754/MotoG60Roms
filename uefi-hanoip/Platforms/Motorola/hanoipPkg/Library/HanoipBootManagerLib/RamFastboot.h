/** @file
  RamFastboot: the RAM root handed from the hanoip UEFI to DarwinBoot.

  Copyright (c) 2026, MotoG60Roms contributors. SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef RAM_FASTBOOT_H_
#define RAM_FASTBOOT_H_

#include <Uefi.h>

//
// UEFI configuration table installed when the PC sends `fastboot continue`: the RAM root lies at
// [Base, Base + Size) inside a reserved region of Capacity bytes (EfiReservedMemoryType).
//
#define RAM_FASTBOOT_TABLE_GUID \
  { 0x7a3c5e91, 0x2b4d, 0x4f6a, { 0x9e, 0x18, 0x6d, 0x0c, 0x5a, 0x73, 0xb2, 0x41 } }

#define RAM_FASTBOOT_TABLE_MAGIC  SIGNATURE_64 ('R', 'A', 'M', 'F', 'B', 'T', '0', '1')

typedef struct {
  UINT64    Magic;
  UINT64    Base;
  UINT64    Capacity;
  UINT64    Size;
  UINT32    Crc32;
  UINT32    Reserved;
} RAM_FASTBOOT_TABLE;

extern EFI_GUID  gRamFastbootTableGuid;

/**
  Runs the fastboot device until the PC sends `continue` (or `reboot`).
**/
EFI_STATUS
RamFastbootRun (
  VOID
  );

#endif
