NTFS_SOURCES := $(filter-out third_party/libntfs_ext/source/ps3_io.c,$(wildcard third_party/libntfs_ext/source/*.c \
                  third_party/libntfs_ext/source/libext2fs/*.c))
