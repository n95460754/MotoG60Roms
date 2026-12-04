# hanoip: panel XML files must come from the Moto G60's own firmware (never from surya).
# The G60 ships with more than one panel vendor. The tested XT2135-2 reports
#   primary-display: tm_ili7807s_fhd_vid   (fastboot getvar all)
# so extract the matching Panel_*.xml from the stock xbl/uefi image (UEFITool/uefi-firmware-parser)
# into Binaries/hanoip/RawFiles/ and list it here, like surya does.
!if $(USE_CUSTOM_DISPLAY_DRIVER) == 1
  FILE FREEFORM = 2BC9BFB4-693B-4E44-A22E-097F392DBBF1 {
    SECTION UI = "Panel_tm_ili7807s_fhd_vid.xml"
    SECTION RAW = Binaries/hanoip/RawFiles/Panel_tm_ili7807s_fhd_vid.xml
  }
!endif

  FILE FREEFORM = A1E235DE-E825-4591-9623-C43175811826 {
    SECTION UI = "SecParti.cfg"
    SECTION RAW = Binaries/hanoip/RawFiles/SecParti.cfg
  }

  FILE FREEFORM = 21E9BDD9-6C3F-4F10-84A5-BBEC322741F1 {
    SECTION UI = "uefipil.cfg"
    SECTION RAW = Binaries/hanoip/RawFiles/uefipil.cfg
  }

  FILE FREEFORM = 45FE4B7C-150C-45DA-A021-4BEB2048EC6F {
    SECTION UI = "QcomChargerCfg.cfg"
    SECTION RAW = Binaries/hanoip/RawFiles/QcomChargerCfg.cfg
  }
