#pragma once

#include <stdint.h>

/* Decode useful bits 31:8; discard the undefined low byte. */
static inline int32_t audio_pcm24_decode(uint32_t slot)
{
    uint32_t value = slot >> 8;
    return (value & 0x800000U) ? (int32_t)value - 16777216 : (int32_t)value;
}
