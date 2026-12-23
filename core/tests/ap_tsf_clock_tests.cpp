#include "drh/ap_tsf_clock.h"
#include "drh/monitor_tsf_clock.h"
#include "drh/monitor_tsf_sample.h"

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
	// Delaying userspace drain must not change the extrapolated hardware TSF.
	constexpr int64_t receivedNs = 1700000000000000000;
	constexpr int64_t capturedUs = 1000000;
	for (const int64_t delayUs : {0, 500, 2500, 20000})
	{
		const auto sample = barista::drh::MonitorTsfSampleTime(capturedUs + delayUs,
			receivedNs + delayUs * 1000, receivedNs);
		expect(sample && *sample == capturedUs, "monitor queue delay changed the clock anchor");
		const uint64_t tsf = 5000000;
		expect(tsf + (capturedUs + delayUs - *sample) == tsf + delayUs,
			"hardware TSF was not advanced by the time spent queued");
	}
	expect(!barista::drh::MonitorTsfSampleTime(capturedUs, receivedNs, 0), "missing timestamp accepted");
	expect(!barista::drh::MonitorTsfSampleTime(capturedUs, receivedNs, receivedNs + 1), "future timestamp accepted");
	expect(!barista::drh::MonitorTsfSampleTime(capturedUs + 2000000, receivedNs + 2000000000, receivedNs),
		"stale monitor sample accepted");

	barista::drh::MonitorTsfClock monitor;
	expect(!monitor.Initialized() && !monitor.Timestamp(capturedUs), "uninitialized monitor clock has a timestamp");
	expect(monitor.Update(0xfffffff0ULL, capturedUs), "initial monitor sample rejected");
	expect(monitor.Timestamp(capturedUs + 32) == 16, "monitor extrapolation did not wrap on the wire");
	// rtw88 zero-extends a 32-bit RX counter. At 71.6 minutes the next
	// sample can be exactly zero; it must replace the pre-wrap anchor.
	expect(monitor.Update(0, capturedUs + 20), "32-bit RX counter wrap rejected");
	expect(monitor.Initialized() && monitor.Timestamp(capturedUs + 25) == 5,
		"zero RX counter lost the hardware clock anchor");
	expect(!monitor.Update(0xfffffff8ULL, capturedUs + 26), "late pre-wrap sample accepted");
	expect(monitor.Timestamp(capturedUs + 30) == 10, "rejected sample changed the clock anchor");
	expect(monitor.Update(25, capturedUs + 40), "monitor did not keep updating after wrap");
	expect(!monitor.Update(25, capturedUs + 41), "duplicate monitor counter accepted");
	expect(!monitor.Update(24, capturedUs + 42), "backward monitor counter accepted");
	expect(!monitor.Update(30, capturedUs + 39), "out-of-order kernel timestamp accepted");
	expect(monitor.Timestamp(capturedUs + 50) == 35, "latest accepted monitor anchor not used");
	monitor = {};
	expect(!monitor.Timestamp(capturedUs), "session reset retained a monitor anchor");
	expect(!monitor.Update(100, 0), "invalid monitor sample time accepted");
	expect(monitor.Update(0, capturedUs), "initial zero counter rejected");
	expect(monitor.Timestamp(capturedUs + 1) == 1, "initial zero counter did not extrapolate");
	monitor = {};
	expect(monitor.Update(0xfffffff0ULL, capturedUs) &&
		monitor.Update(0x100000020ULL, capturedUs + 48), "full-width RX counter wrap rejected");
	expect(monitor.Timestamp(capturedUs + 64) == 48, "full-width monitor counter extrapolation failed");
	expect(!monitor.Update(0x100000010ULL, capturedUs + 65), "backward full-width counter accepted");
	monitor = {};
	expect(monitor.Update(10, capturedUs), "serial ordering fixture failed");
	expect(!monitor.Update(0x8000000aULL, capturedUs + 1), "ambiguous half-range counter accepted");
	expect(!monitor.Update(11, capturedUs + 0x80000000LL), "ambiguous long sample gap accepted");
	// Direct AP timing, including an outage spanning a wire rollover.
	constexpr int64_t host = 1000000;
	constexpr uint32_t ap = 0xfffa0000;
	barista::drh::ApTsfClock clock;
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
