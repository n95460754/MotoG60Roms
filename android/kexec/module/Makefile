# make -C KERNEL_TREE O=KERNEL_OUT M=this directory HAKIOS_FOR="uname -v of the kernel" modules        (build_module.sh)
obj-m := hakios_kexec.o
hakios_kexec-y := main.o jump.o
D := $(srctree)/drivers/gpu/drm/msm
ccflags-y := -I$(srctree)/include/drm -I$(D) -I$(D)/dsi-staging -I$(D)/dp -I$(D)/display-manager -I$(D)/dsi -I$(D)/sde \
	-I$(D)/hdmi -DHAKIOS_FOR='"$(HAKIOS_FOR)"'
asflags-y := -I$(srctree)/arch/arm64/kernel
