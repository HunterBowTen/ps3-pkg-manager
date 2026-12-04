 #include <stddef.h>
#include <lv2/system.h>
#include <lv2/systime.h>
#include <mbedtls/platform_time.h>

mbedtls_ms_time_t mbedtls_ms_time(void)
{
    return (mbedtls_ms_time_t) (sysGetSystemTime() / 1000);
}

#define PS3_RANDOM_CHUNK 4096

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    (void) data;
    size_t done = 0;
    while (done < len) {
        size_t n = len - done < PS3_RANDOM_CHUNK ? len - done : PS3_RANDOM_CHUNK;
        if (sysGetRandomNumber(output + done, n) != 0) break;
        done += n;
    }
    *olen = done;
    return 0;
}
