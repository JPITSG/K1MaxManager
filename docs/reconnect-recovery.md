# Reconnect recovery after long idle

The reported failure occurs after roughly 24 hours or longer of Bluetooth idle:
typing no longer reconnects, but moving the transport slider away from Bluetooth
and back restores the connection. The user reports that the matching STM32 build
and custom radio 0.2.8 are installed. That timing matches the configured 24-hour
connected-idle timeout.

## Confirmed defect and limits

An ordinary keypress set `WT_RECONNECTING` before sending CONNECT. Every later
keypress was rejected while that state remained set, with no local deadline.
Normal disconnected/connected notifications cleared the condition, but a missing
terminal notification left it stuck indefinitely. `EVT_SLEEP` also failed to
leave `WT_RECONNECTING`. The slider uses `wireless_connect_ex`, which bypasses
the ordinary reconnect guard.

The radio's status publisher can replace an unread disconnected notification
with a subsequent sleep notification. Tests of the actual STM32 state machine,
SPI parser and board callbacks reproduce both recovery failures. The precise
notification sequence on the user's physical keyboard has not been captured;
the tests establish the software defect, not that final causal link.

## Correction

- A sleep event now transitions a reconnecting keyboard to `WT_SUSPEND`, using
  the existing sleep cleanup and indication path.
- If the final notification never arrives, a later nonempty input report can
  retry after the radio's attempt timeout plus a one-second grace period. The
  normal five-second attempt therefore has a six-second base recovery deadline.
  Explicit requests with a different timeout receive a matching deadline. The
  RTC guard adds a 50% clock allowance: nine RTC seconds for the default attempt.
- The deadline starts when CONNECT is actually written over SPI, including a
  write delayed by the wake pulse or READY. An outstanding wake or queued control
  prevents an additional ordinary retry. Repeated reconnect status packets do
  not keep extending the deadline.
- Reconnect timestamps use the existing RTC, including its calendar date. QMK's
  timer cannot measure time across MCU STOP (it is frozen through a radio-only
  wake, and otherwise jumps ahead by about 11.9 hours when `halInit()` restarts
  TIM2), and the old RTC time-of-day helper repeats every day; neither would
  measure a full-day sleep correctly. The new unsigned millisecond timestamp
  handles midnight, month/year boundaries and leap years. Boot programs a valid
  calendar date so that the hardware's date rollover is defined.
- Explicit host/slider requests arm the same throttle. The one-time power-on
  connect that follows module configuration therefore bypasses it; see the
  [2026-11-09 audit](audit-fixes.md#audit-2026-11-09).
- The one-second throttle still limits retries after an explicit failure/sleep
  notification, with the same RTC allowance. Empty releases and background task
  polling never initiate a retry. Pairing, PIN entry, critical-battery guards and
  explicit host selection retain their existing roles.

The board uses an uncalibrated LSI oscillator for RTC, with a divide-by-32768
prescaler. ST specifies a 17–47 kHz range in [the STM32F401xB/xC datasheet,
Table 40](https://www.st.com/resource/en/datasheet/stm32f401vc.pdf). The 50%
allowance exceeds the maximum fast-clock ratio, preserving the attempt and
notification grace even at that end of the range. On a slower clock the fallback
takes longer. A normal disconnected/sleep notification ends the attempt without
waiting for this fallback deadline.

This is a keyboard-only change. It adds no RTC alarm, periodic reconnect or
keepalive. Normal connected typing and task polling do not read the new clock.
Radio firmware 0.2.8, the 24-hour idle timeout, sleep policy and radio connection
parameters are unchanged. No measured battery-life claim is made.

## Validation

[Wireless regressions](../tests/wireless.c) cover silent and sleep-ended attempts,
retry throttling, delayed sends, explicit timeout/host requests, radio-initiated
reconnects, repeated status, timer rollover, empty releases and protected states.

[The integrated regression](../tests/radio_reconnect.c) links the production
wireless state machine, report queue, SPI driver, board callbacks and RTC helper.
Hardware transfers and clocks are modeled. It exercises normal completion,
missing notifications, sleep, combined reset/disconnect, a full-day STOP with
the QMK timer frozen, slow READY, duplicate status, a fast LSI clock, startup
configuration and calendar boundaries. The silent and sleep cases fail against the original
wireless implementation and pass with this correction. Existing Caps/report
delivery tests also pass.

The current build identity and full-suite result are recorded in
[validation](validation.md) and the generated `dist/manifest.json`.

Physical acceptance remains pending: leave Bluetooth idle beyond the 24-hour
cutoff and verify that keypresses restore typing without the slider. Also check
recovery when the host is unavailable for the first attempt, then returns;
host-slot changes, pairing, USB/2.4 GHz switching and Caps followed by rapid
typing should continue to behave normally. No device was flashed during this
change.
