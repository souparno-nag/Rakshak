/* CRC-32/IEEE 802.3 (reflected, poly 0xEDB88320, init and xorout 0xFFFFFFFF). Check value of "123456789": 0xCBF43926. */
#pragma once
#include <stddef.h>
#include <stdint.h>

uint32_t rk_crc32(const void *data, size_t n);
