#include "PowerJson.h"

namespace
{

    // format "Error" or number with precision into out stream
    inline void writeQuotedMetric(Print &out, const char *key, float v, uint8_t prec)
    {
        out.print('"');
        out.print(key);
        out.print("\":\"");
        if (isnan(v))
        {
            out.print(F("Error"));
        }
        else
        {
            // Use String(double,int) to avoid overload ambiguity
            out.print(String(static_cast<double>(v), static_cast<int>(prec)));
        }
        out.print('"');
    }

} // anonymous

namespace PowerJson
{

    void writeDevicesJson(
        Print &out,
        const uint8_t *sensors, size_t maxDevs,
        const uint8_t *phases,
        const float *voltage,
        const float *current,
        const float *power,
        const float *energy,
        const float *frequency,
        const float *pf)
    {
        out.print('{');
        out.print(F("\"devices\":["));

        bool first = true;
        for (size_t i = 0; i < maxDevs; ++i)
        {
            if (!sensors[i] || sensors[i] == 0xF8)
                continue; // skip empty slots and the factory address

            if (!first)
                out.print(',');
            first = false;

            out.print('{');
            // index is 1-based in your UI
            out.print(F("\"index\":"));
            out.print(i + 1);
            out.print(',');
            out.print(F("\"addr\":"));
            out.print(sensors[i]);
            out.print(',');
            out.print(F("\"phase\":"));
            out.print((phases && phases[i]) ? phases[i] : (uint8_t)(i + 1));
            out.print(',');

            // metrics (quoted strings to keep "Error" consistent with your UI)
            writeQuotedMetric(out, "voltage", voltage[i], 1);
            out.print(',');
            writeQuotedMetric(out, "current", current[i], 2);
            out.print(',');
            writeQuotedMetric(out, "power", power[i], 1);
            out.print(',');
            writeQuotedMetric(out, "energy", energy[i], 3);
            out.print(',');
            writeQuotedMetric(out, "frequency", frequency[i], 1);
            out.print(',');
            writeQuotedMetric(out, "pf", pf[i], 2);

            out.print('}');
        }

        out.print(']'); // end devices
        out.print('}'); // end root
    }

} // namespace PowerJson