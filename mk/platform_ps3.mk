PLATFORM_PS3_USB_SOURCES   := source/platform/usb_ext_ps3.cpp
PLATFORM_PS3_SOURCES       := source/platform/http_ps3.cpp source/platform/curl_transfer.cpp source/platform/platform_ps3.cpp \
                              source/platform/rsxutil.cpp source/platform/audio_ps3.cpp \
                              source/platform/rsx_renderer.cpp source/platform/rsx_check.cpp \
                              source/platform/live_log_ps3.cpp
PLATFORM_PS3_FATFS_SOURCES := source/platform/ps3_fatfs_disk.c
PLATFORM_PS3_VERTEX_SHADERS   := $(wildcard source/platform/shaders/*.vcg)
PLATFORM_PS3_FRAGMENT_SHADERS := $(wildcard source/platform/shaders/*.fcg)
