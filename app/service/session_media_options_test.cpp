#include "session_media_options.h"

#include <stdexcept>

namespace
{
void Check(barista::SessionMediaOptions options, const QString& periodic, const QString& tsf)
{
    QProcessEnvironment env;
    options.ApplyTo(env);
    if (env.value("DRCD_PERIODIC_IDR") != periodic || env.value("DRCD_EXPERIMENTAL_TSF") != tsf)
        throw std::runtime_error("Unexpected GamePad media settings in the worker environment");
}
}

int main()
{
    Check({}, "0", "0");
    Check({true}, "1", "0");
    Check({false, true}, "0", "1");
    Check({true, true}, "1", "1");
}
