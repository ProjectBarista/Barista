#include "drh/portable_ap_tsf_clock.h"

#include <cstdlib>
#include <iostream>

namespace
{
void expect(bool condition, const char* message)
{
	if (!condition)
	{
		std::cerr << message << '\n';
		std::exit(1);
	}
}
}

int main()
{
	// Direct AP timing, including an outage spanning a wire rollover.
	constexpr int64_t host = 1000000;
	constexpr uint32_t ap = 0xfffa0000;
	barista::drh::PortableApTsfClock clock;
	expect(!clock.Healthy(host) && !clock.Timestamp(host), "cold register clock published");
	for (int i = 0; i < 12; ++i)
	{
		const auto t = host + 4000 * i;
		expect(!clock.SampleRegister(1, t, t), "inactive port accepted");
		expect(!clock.SampleRegister(500, t, t), "frozen register accepted");
		expect(!clock.SampleRegister(500 + 4000 * i, t, t + 1001), "slow register accepted");
	}
	clock = {};
	for (int i = 0; i < 7; ++i)
	{
		const auto t = host + 4000 * i;
		expect(clock.SampleRegister(ap + 4000 * i, t - 40, t + 40) == (i == 6),
			"wrong register acquisition window");
	}
	expect(clock.Healthy(host + 24000) && clock.Timestamp(host + 25000) == ap + 25000,
		"register midpoint or extrapolation failed");
	expect(!clock.SampleRegister({}, host + 120000, host + 120000), "failed read accepted");
	expect(!clock.SampleRadiotap(14, 100, host + 120000) && clock.Healthy(host + 120000),
		"transient failure changed clock");
	expect(clock.SampleRegister(ap + 220000, host + 220000, host + 220000),
		"transient read did not recover");
	expect(!clock.SampleRegister(42, host + 320000, host + 320000), "AP reset adopted");
	expect(!clock.SampleRegister(ap + 220000, host + 420000, host + 420000),
		"nonadvancing AP sample accepted");
	expect(!clock.SampleRadiotap({}, -1, host + 520000) &&
		!clock.SampleRadiotap(42, 100001, host + 520000), "stale backup accepted");
	const auto direct = clock;
	expect(clock.RegisterMinusRx(ap + 450000 + 600000000u, 100, host + 450000) == -600000000,
		"wrong signed register minus RX estimate across wrap");
	expect(!clock.RegisterMinusRx(42, 100001, host + 450000), "stale RX used to measure offset");
	// The transport must be able to take over without waiting for a blocked
	// register read to finish. Its late completion cannot invalidate the backup.
	for (uint32_t dt = 500000; dt <= 1500000; dt += 100000)
		expect(clock.SampleRadiotap(dt, 10, host + dt), "stalled register blocked RX handoff");
	expect(!clock.SampleRegister(ap + 350000, host + 350000, host + 1550000) &&
		clock.Healthy(host + 1550000) && clock.Timestamp(host + 1550000) == ap + 1550000,
		"late register read damaged active RX clock");
	expect(!clock.RegisterMinusRx(42, 0, host + 1550000), "backup compared with itself");
	for (const uint32_t gap : {0u, 840000000u, 0u - 600000000u, 0x80000000u})
	{
		clock = direct;
		for (uint32_t elapsed = 520000; elapsed <= 2520000; elapsed += 100000)
		{
			const auto t = host + elapsed;
			const auto rx = ap + elapsed + gap;
			expect(clock.SampleRadiotap(rx, 100, t), "could not track fresh backup");
			expect(clock.UsingRadiotap() && clock.Healthy(t) && clock.Timestamp(t) == ap + elapsed,
				"radiotap changed the AP epoch");
			expect(!clock.SampleRadiotap(rx + 1000, 1100, t + 1000), "reused one RX observation");
			expect(!clock.SampleRegister(ap + elapsed + 2000, t + 2000, t + 2000),
				"switched back to registers after handoff");
		}
		expect(!clock.SampleRadiotap(ap + 2620000 + gap + 50000, 5, host + 2620000),
			"large RX jump accepted after handoff");
		expect(!clock.Healthy(host + 3520000), "stale backup still enabled media");
	}
	clock = direct;
	expect(!clock.Healthy(host + 1220000) && !clock.SampleRadiotap(42, 0, host + 1220000),
		"expired reference bridged to uncalibrated RX");
	clock = {};
	expect(!clock.UsingRadiotap() && !clock.Timestamp(host + 1220000), "session retained backup");
	std::cout << "AP TSF clock tests passed\n";
}
