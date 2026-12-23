#include "drh/runtime_transport.h"

#include <cstdlib>
#include <iostream>
#include <string>

namespace
{
void Check(bool ok, const std::string& reason)
{
    if (!ok)
    {
        std::cerr << reason << '\n';
        std::exit(1);
    }
}
}

int main()
{
    using namespace barista::drh;
    // Exercise the real worker environment and a reused transport without a radio.
    RuntimeTransport transport;
    RuntimeTransportConfig config;
    config.console_address = "127.0.0.1";
    config.gamepad_address = "127.0.0.2";
    std::string error;
    unsetenv("DRCD_AP_TSF_CLOCK");
    unsetenv("DRCD_TSF_FILE");
    unsetenv("DRCD_EXPERIMENTAL_TSF");
    const auto run = [&](bool enabled) {
        const bool started = transport.start(config, error);
        Check(started, error);
        transport.stop();
        bool optedIn = false, fallback = false;
        while (const auto line = transport.consume_status_event())
        {
            optedIn |= *line == "Media clock: experimental TSF enabled";
            fallback |= line->starts_with("Media clock: transport-relative fallback");
        }
        Check(optedIn == enabled, "unexpected experimental TSF state for this session");
        Check(fallback, "no radio must retain the elapsed-time fallback");
    };
    run(false);
    setenv("DRCD_EXPERIMENTAL_TSF", "1", 1);
    run(true);
    setenv("DRCD_EXPERIMENTAL_TSF", "0", 1);
    run(false);

    setenv("DRCD_EXPERIMENTAL_TSF", "1", 1);
    setenv("DRCD_TSF_FILE", "/dev/null", 1);
    Check(!transport.start(config, error) && error.starts_with("Explicit TSF file"),
        "a forced invalid clock must not silently fall back");
    unsetenv("DRCD_TSF_FILE");
    run(true);
}
