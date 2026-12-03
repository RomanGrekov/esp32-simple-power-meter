#pragma once
#include <Arduino.h> // for Print, String, isnan
#include <stddef.h>  // for size_t
#include <stdint.h>

namespace PowerJson
{

    // Writes JSON to any Print (e.g., AsyncResponseStream, WiFiClient, Serial)
    void writeDevicesJson(
        Print &out,
        const uint8_t *sensors, size_t maxDevs,
        const uint8_t *phases,
        const float *voltage,
        const float *current,
        const float *power,
        const float *energy,
        const float *frequency,
        const float *pf);

} // namespace PowerJson