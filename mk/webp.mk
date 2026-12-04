WEBP_UNUSED := $(wildcard third_party/libwebp/src/dsp/enc*.c third_party/libwebp/src/dsp/cost*.c \
                 third_party/libwebp/src/dsp/lossless_enc*.c third_party/libwebp/src/dsp/ssim*.c \
                 third_party/libwebp/src/dsp/*_mips32.c third_party/libwebp/src/dsp/*_mips_dsp_r2.c \
                 third_party/libwebp/src/dsp/*_msa.c third_party/libwebp/src/utils/bit_writer_utils.c \
                 third_party/libwebp/src/utils/huffman_encode_utils.c \
                 third_party/libwebp/src/utils/quant_levels_utils.c)
WEBP_SOURCES := $(filter-out $(WEBP_UNUSED),$(wildcard third_party/libwebp/src/dec/*.c \
                  third_party/libwebp/src/dsp/*.c third_party/libwebp/src/utils/*.c))
