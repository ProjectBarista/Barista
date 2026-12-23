#include "drh/rtw89_tsf.h"

#include <array>
#include <cstdlib>
#include <iostream>

namespace
{
using namespace barista::drh;

void Expect(bool ok, const char* message)
{
    if (!ok)
    {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

void CheckPorts(Rtw89Mac mac, uint32_t base)
{
    std::array<std::optional<uint32_t>, 5> configs{0, 4, 0x0c04, 0x1804, 0x1c00};
    const auto read = [&](uint32_t address) {
        const auto delta = address - base;
        Expect(delta % 0x40 == 0 && delta / 0x40 < configs.size(), "unexpected register");
        return configs[delta / 0x40];
    };
    Expect(!FindRtw89ApPort(mac, read), "accepted inactive or non-AP port");
    for (uint32_t i = 0; i < configs.size(); ++i)
    {
        configs[i] = 0x81c0c;
        const auto port = FindRtw89ApPort(mac, read);
        Expect(port && port->index == i && port->tsfLow == base + i * 0x40 + 0x38,
            "wrong AP counter");
        configs[i] = 0;
    }
    configs[0] = configs[3] = 0x1c04;
    Expect(!FindRtw89ApPort(mac, read), "ambiguous ports accepted");
    configs[3].reset();
    Expect(!FindRtw89ApPort(mac, read), "partial register scan accepted");
}
}

int main()
{
    for (auto driver : {"rtw89_8851be", "rtw89_8851bu", "rtw89_8852ae", "rtw89_8852au",
            "rtw89_8852be", "rtw89_8852bu", "rtw89_8852bte", "rtw89_8852ce", "rtw89_8852cu_git"})
        Expect(Rtw89MacForDriver(driver) == Rtw89Mac::Ax, "unrecognized AX MAC");
    for (auto driver : {"rtw89_8922ae", "rtw89_8922ae_git", "rtw89_8922au", "rtw89_8922de"})
        Expect(Rtw89MacForDriver(driver) == Rtw89Mac::Be, "unrecognized BE MAC");
    for (auto driver : {"", "mt7921e", "mt7925u", "iwlwifi", "rtw_8821ce", "rtl8xxxu",
            "rtw89_9999ae", "rtw89_8922ae_extra", "rtw89_8922ae_git_git", "other_rtw89_8922ae"})
        Expect(!Rtw89MacForDriver(driver), "unknown driver allowed to read Realtek registers");
    CheckPorts(Rtw89Mac::Ax, 0xc400);
    CheckPorts(Rtw89Mac::Be, 0x10400);
    Expect(ParseRtw89Register("get 4 bytes at 0x00010438=0x1234abcd\n", 0x10438) == 0x1234abcd,
        "valid BE sample rejected");
    Expect(ParseRtw89Register("get 4 bytes at 0x0000c438=0x00000000", 0xc438) == 0,
        "zero word lost");
    for (auto reply : {"", "get 2 bytes at 0x00010438=0x12345678",
            "get 4 bytes at 0x0000c438=0x12345678", "get 4 bytes at 0x00010438=0x1234",
            "get 4 bytes at 0x00010438=0x1234567g", "get 4 bytes at 0x00010438=0x123456789",
            "get 4 bytes at 0x00010438=0xffffffff", "get 4 bytes at 0x00010438=0xdeadbeef",
            "get 4 bytes at 0x00010438=0xeaeaeaea", "get 4 bytes at 0x00010438=0xbabecafe"})
        Expect(!ParseRtw89Register(reply, 0x10438), "invalid debugfs reply accepted");
    std::cout << "rtw89 driver, port and register tests passed\n";
}
