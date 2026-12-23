#pragma once

#include <QProcessEnvironment>

namespace barista
{
struct SessionMediaOptions
{
    bool periodicKeyframes = false;
    bool experimentalTsf = false;

    void ApplyTo(QProcessEnvironment& env) const
    {
        env.insert("DRCD_PERIODIC_IDR", periodicKeyframes ? "1" : "0");
        env.insert("DRCD_EXPERIMENTAL_TSF", experimentalTsf ? "1" : "0");
    }
};
}
